// Copyright 2026 The Venetium-symbian Authors. GPL-3.0 (see LICENSE).
//
// Threads, futexes, clocks, and the way of a call to who answers it.

#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include "linux_abi.h"
#include "vsk.h"

namespace {

// ---- a small heap of the kernel's own, in one mapping after another -------------------------

VskLock g_heap_lock;
struct Block { Block* next; };
const size_t kSizes[] = {32, 64, 128, 256, 512, 1024, 2048, 4096, 20480};
Block* g_blocks[sizeof kSizes / sizeof *kSizes];
char* g_fresh; size_t g_fresh_left;

// ---- threads ---------------------------------------------------------------------------------

VskLock g_thread_lock;
int g_last_tid = 1;

// ---- futexes ----------------------------------------------------------------------------------

const int kBuckets = 64;
struct Bucket { VskLock lock; VskThread* first; };
Bucket g_buckets[kBuckets];
inline Bucket* BucketOf(uintptr_t at) { return &g_buckets[(at >> 2 ^ at >> 9) % kBuckets]; }

void Append(Bucket* b, VskThread* t) { t->next = NULL; VskThread** p = &b->first; while (*p) p = &(*p)->next; *p = t; }

// `deadline`: monotonic nanoseconds, < 0: none.
long FutexWait(uintptr_t at, int value, vsk_i64 deadline, unsigned bits) {
  VskThread* self = vsk_self();
  Bucket* b = BucketOf(at);
  {
    VskGuard guard(&b->lock);
    if (*(volatile int*)at != value) return -L_EAGAIN;
    self->futex = at; self->futex_bits = bits; self->queued = 1;
    Append(b, self);
  }
  vsk_i64 us = -1;
  if (deadline >= 0) { us = (deadline - vsk_port_monotonic_ns() + 999) / 1000; if (us < 0) us = 0; }
  if (vsk_port_sem_wait(&self->sem, us)) return 0;
  // The time is over -- unless somebody wakes it just now. (It may have been
  // moved to another bucket: REQUEUE.)
  for (;;) {
    uintptr_t where = self->futex;
    b = BucketOf(where);
    vsk_port_lock(&b->lock);
    if (self->futex == where) break;
    vsk_port_unlock(&b->lock);
  }
  bool waiting = self->queued;
  if (waiting) {
    for (VskThread** p = &b->first; *p; p = &(*p)->next) if (*p == self) { *p = self->next; break; }
    self->queued = 0;
  }
  vsk_port_unlock(&b->lock);
  if (waiting) return -L_ETIMEDOUT;
  vsk_port_sem_wait(&self->sem, -1);
  return 0;
}

long FutexWake(uintptr_t at, int count, unsigned bits) {
  Bucket* b = BucketOf(at);
  VskGuard guard(&b->lock);
  int woken = 0;
  for (VskThread** p = &b->first; *p && woken < count;) {
    VskThread* t = *p;
    if (t->futex == at && (t->futex_bits & bits)) { *p = t->next; t->queued = 0; woken++; vsk_port_sem_post(&t->sem); }
    else p = &t->next;
  }
  return woken;
}

long FutexRequeue(uintptr_t at, int wake, int move, uintptr_t to, bool compare, int value) {
  Bucket* a = BucketOf(at);
  Bucket* b = BucketOf(to);
  Bucket* first = a < b ? a : b;
  Bucket* second = a < b ? b : a;
  vsk_port_lock(&first->lock);
  if (second != first) vsk_port_lock(&second->lock);
  long done = 0;
  if (compare && *(volatile int*)at != value) done = -L_EAGAIN;
  else {
    int woken = 0, moved = 0;
    for (VskThread** p = &a->first; *p;) {
      VskThread* t = *p;
      if (t->futex != at || (woken >= wake && moved >= move)) { p = &t->next; continue; }
      *p = t->next;
      if (woken < wake) { woken++; t->queued = 0; vsk_port_sem_post(&t->sem); }
      else { moved++; t->futex = to; Append(b, t); if (a == b) break; }
    }
    done = woken + moved;
  }
  if (second != first) vsk_port_unlock(&second->lock);
  vsk_port_unlock(&first->lock);
  return done;
}

long Futex(uintptr_t at, int op, int value, vsk_i64 time, uintptr_t at2, unsigned value3, int value2) {
  int command = op & 127;
  switch (command) {
    case L_FUTEX_WAIT: return FutexWait(at, value, time < 0 ? -1 : vsk_port_monotonic_ns() + time, ~0u);
    case L_FUTEX_WAIT_BITSET: {
      if (time >= 0 && (op & L_FUTEX_REALTIME)) { time -= vsk_port_realtime_ns() - vsk_port_monotonic_ns(); if (time < 0) time = 0; }
      return FutexWait(at, value, time, value3);
    }
    case L_FUTEX_WAKE: return FutexWake(at, value, ~0u);
    case L_FUTEX_WAKE_BITSET: return FutexWake(at, value, value3);
    case L_FUTEX_REQUEUE: return FutexRequeue(at, value, value2, at2, false, 0);
    case L_FUTEX_CMP_REQUEUE: return FutexRequeue(at, value, value2, at2, true, value3);
  }
  return -L_ENOSYS;
}

VskThread* NewThread() {
  VskThread* t = (VskThread*)vsk_alloc(sizeof(VskThread));
  if (!t) return NULL;
  memset(t, 0, sizeof *t);
  if (vsk_port_sem_init(&t->sem) < 0) { vsk_free(t); return NULL; }
  VskGuard guard(&g_thread_lock);
  t->tid = g_last_tid++;
  return t;
}

long StartThread(int (*fn)(void*), uintptr_t sp, void* arg, int* tid, int* clear) {
  VskThread* t = NewThread();
  if (!t) return -L_ENOMEM;
  t->fn = fn; t->arg = arg; t->sp = sp; t->clear_tid = clear;
  uintptr_t slot = sp & -(uintptr_t)VS_STACK_SLOT;
  ((VskThread**)slot)[2] = t;
  int id = t->tid;
  if (tid) *tid = id;
  int r = vsk_port_thread_start(t);
  if (r < 0) { vsk_port_sem_free(&t->sem); vsk_free(t); return r; }
  return id;
}

vsk_i64 Clock(int id) {
  switch (id) {
    case 0: case 5: return vsk_port_realtime_ns();
    case 2: case 3: return vsk_port_thread_cpu_ns();
    default: return id < 0 ? vsk_port_thread_cpu_ns() : vsk_port_monotonic_ns();
  }
}

long Sleep(int clock, int flags, vsk_i64 ns) {
  if (flags & 1) ns -= Clock(clock);
  if (ns <= 0) return 0;
  VskThread* self = vsk_self();
  vsk_i64 end = vsk_port_monotonic_ns() + ns;
  // (Nobody posts to a thread that is in no list.)
  while ((ns = end - vsk_port_monotonic_ns()) > 0) vsk_port_sem_wait(&self->sem, (ns + 999) / 1000);
  return 0;
}

void To32(l_timespec32* t, vsk_i64 ns) { t->tv_sec = (int)(ns / 1000000000); t->tv_nsec = (int)(ns % 1000000000); }
void To64(l_timespec64* t, vsk_i64 ns) { t->tv_sec = ns / 1000000000; t->tv_nsec = ns % 1000000000; }
vsk_i64 From64(const l_timespec64* t) { return t ? t->tv_sec * 1000000000ll + (int32_t)t->tv_nsec : -1; }
vsk_i64 From32(const l_timespec32* t) { return t ? t->tv_sec * 1000000000ll + t->tv_nsec : -1; }

}  // namespace

void* vsk_alloc(size_t size) {
  size_t k = 0;
  while (k < sizeof kSizes / sizeof *kSizes && kSizes[k] < size + 8) k++;
  if (k == sizeof kSizes / sizeof *kSizes) {
    long p = vsk_mmap(0, size + 8, 3, L_MAP_PRIVATE | L_MAP_ANONYMOUS, -1, 0);
    if (p < 0 && p > -4096) return NULL;
    ((size_t*)p)[0] = size + 8; ((size_t*)p)[1] = ~0u;
    return (char*)p + 8;
  }
  VskGuard guard(&g_heap_lock);
  Block* b = g_blocks[k];
  if (b) g_blocks[k] = b->next;
  else {
    if (g_fresh_left < kSizes[k]) {
      long p = vsk_mmap(0, 65536, 3, L_MAP_PRIVATE | L_MAP_ANONYMOUS, -1, 0);
      if (p < 0 && p > -4096) return NULL;
      g_fresh = (char*)p; g_fresh_left = 65536;
    }
    b = (Block*)g_fresh; g_fresh += kSizes[k]; g_fresh_left -= kSizes[k];
  }
  ((size_t*)b)[1] = k;
  return (char*)b + 8;
}

void vsk_free(void* p) {
  if (!p) return;
  size_t* b = (size_t*)((char*)p - 8);
  if (b[1] == ~0u) { vsk_munmap((uintptr_t)b, b[0]); return; }
  VskGuard guard(&g_heap_lock);
  size_t k = b[1];
  ((Block*)b)->next = g_blocks[k];
  g_blocks[k] = (Block*)b;
}

void vsk_logf(const char* format, ...) {
  char text[400];
  va_list list;
  va_start(list, format);
  int n = vsnprintf(text, sizeof text, format, list);
  va_end(list);
  if (n > (int)sizeof text - 1) n = sizeof text - 1;
  vsk_port_log(text, n);
}

int vsk_init() {
  vsk_port_lock_init(&g_heap_lock);
  vsk_port_lock_init(&g_thread_lock);
  for (int i = 0; i < kBuckets; i++) vsk_port_lock_init(&g_buckets[i].lock);
  int r = vsk_memory_init();
  if (r < 0) return r;
  return vsk_files_init();
}

// Runs on the small stack of the system's.
extern "C" void vsk_switch_stack(void* thread, uintptr_t sp, uintptr_t* native_sp);
extern "C" void vsk_switch_back(uintptr_t native_sp) __attribute__((noreturn));
asm(".text\n.arm\n.p2align 2\n"
    ".global vsk_switch_stack\n.type vsk_switch_stack,%function\nvsk_switch_stack:\n"
    "  push {r4-r11,lr}\n"
    "  str sp, [r2]\n"
    "  mov sp, r1\n"
    "  mov r11, #0\n"
    "  mov lr, #0\n"
    "  b vsk_thread_body\n"
    ".global vsk_switch_back\n.type vsk_switch_back,%function\nvsk_switch_back:\n"
    "  mov sp, r0\n"
    "  pop {r4-r11,pc}\n");

// On the thread's own stack.
extern "C" __attribute__((used)) void vsk_thread_body(void* thread) {
  VskThread* t = (VskThread*)thread;
  t->fn(t->arg);
  vsk_call(N_exit, 0, 0, 0, 0, 0, 0);
}

static uintptr_t g_free_slot_of(VskThread* t) { return t->futex; }

void vsk_thread_main(void* argument) {
  VskThread* t = (VskThread*)argument;
  vsk_switch_stack(t, t->sp, &t->native_sp);
  // It has ended; its stack is not in use any more.
  uintptr_t slot = g_free_slot_of(t);
  if (slot) vsk_stack_free(slot);
  int* clear = t->clear_tid;
  vsk_port_sem_free(&t->sem);
  vsk_free(t);
  if (clear) { __atomic_store_n(clear, 0, __ATOMIC_SEQ_CST); FutexWake((uintptr_t)clear, 1, ~0u); }
}

extern "C" void vsk_adopt(uintptr_t slot) {  // the first thread's
  VskThread* t = NewThread();
  ((VskThread**)slot)[2] = t;
}

long vsk_call(long n, long a, long b, long c, long d, long e, long f) {
  switch (n) {
    // The ones that count.
    case N_futex_time64: {
      int command = b & 127;
      bool timed = command == L_FUTEX_WAIT || command == L_FUTEX_WAIT_BITSET;
      return Futex(a, b, c, timed ? From64((l_timespec64*)d) : -1, e, f, d);
    }
    case N_futex: {
      int command = b & 127;
      bool timed = command == L_FUTEX_WAIT || command == L_FUTEX_WAIT_BITSET;
      return Futex(a, b, c, timed ? From32((l_timespec32*)d) : -1, e, f, d);
    }
    case N_clock_gettime64: To64((l_timespec64*)b, Clock(a)); return 0;
    case N_clock_gettime: To32((l_timespec32*)b, Clock(a)); return 0;
    case N_clock_getres_time64: if (b) To64((l_timespec64*)b, 1000000); return 0;
    case N_clock_getres: if (b) To32((l_timespec32*)b, 1000000); return 0;
    case N_gettimeofday: { vsk_i64 t = vsk_port_realtime_ns(); if (a) { ((int*)a)[0] = (int)(t / 1000000000); ((int*)a)[1] = (int)(t % 1000000000 / 1000); } return 0; }
    case N_clock_nanosleep_time64: return Sleep(a, b, From64((l_timespec64*)c));
    case N_clock_nanosleep: return Sleep(a, b, From32((l_timespec32*)c));
    case N_nanosleep: return Sleep(1, 0, From32((l_timespec32*)a));
    case N_sched_yield: vsk_port_sem_wait(&vsk_self()->sem, 1); return 0;

    case N_mmap2: return vsk_mmap(a, b, c, d, e, (vsk_i64)(unsigned long)f * 4096);
    case N_munmap: return vsk_munmap(a, b);
    case N_mprotect: return vsk_mprotect(a, b, c);
    case N_madvise: return vsk_madvise(a, b, c);
    case N_mremap: return vsk_mremap(a, b, c, d, e);
    case N_brk: return 0;  // (the libc takes mmap() then)
    case N_msync: case N_mlock: return 0;
    case VS_SYS_decommit: return vsk_decommit(a, b);
    case VS_SYS_commit: return vsk_mprotect(a, b, 3);

    case VS_SYS_stack_alloc: return vsk_stack_alloc(a);
    case VS_SYS_stack_free: vsk_stack_free(a); return 0;
    case VS_SYS_thread_start: return StartThread((int (*)(void*))a, b, (void*)c, (int*)d, (int*)e);
    case VS_SYS_exit_free: { VskThread* t = vsk_self(); t->futex = a; vsk_switch_back(t->native_sp); }
    case N_exit: { VskThread* t = vsk_self(); t->futex = 0; vsk_switch_back(t->native_sp); }
    case N_exit_group: vsk_port_exit(a);
    case N_tkill: case N_tgkill: case N_kill: {
      int signal = n == N_tgkill ? c : b;
      if (!signal) return 0;
      vsk_logf("signal %d: the end\n", signal);
      vsk_port_exit(128 + signal);
    }

    case VS_SYS_log: vsk_port_log((const char*)a, b); return 0;
    case VS_SYS_cacheflush: vsk_port_cacheflush(a, b); return 0;
    case VS_SYS_memory: vsk_port_memory_info((VsMemory*)a); vsk_memory_count((VsMemory*)a); return 0;

    case VS_SYS_scrolling: vsk_port_scrolling(a != 0); return 0;
    case VS_SYS_idle: return vsk_port_idle_ms();
    case VS_SYS_memory_tell: vsk_memory_tell(); return 0;
    case VS_SYS_resolve: return vsk_port_resolve((const char*)a, (void*)b, c);

    case N_getpid: return 1;
    case N_getppid: return 0;
    case N_gettid: case N_set_tid_address: return vsk_self()->tid;
    case N_getuid32: case N_geteuid32: case N_getgid32: case N_getegid32: return 0;
    case N_getsid: return 1;
    case N_setpriority: vsk_port_thread_priority(b ? b : vsk_self()->tid, c); return 0;
    case N_rt_sigaction: if (c) memset((void*)c, 0, 20); return 0;
    case N_rt_sigprocmask: if (c) memset((void*)c, 0, d); return 0;
    case N_sigaltstack: case N_set_robust_list: case N_setitimer: return 0;
    case N_prctl: if (a == 15 && b) vsk_port_thread_name(vsk_self()->tid, (const char*)b); return 0;
    case N_membarrier: return a == 0 ? 0x18 : (__sync_synchronize(), 0);
    case N_getrandom: vsk_port_random((void*)a, b); return b;
    case N_getcpu: if (a) *(unsigned*)a = 0; if (b) *(unsigned*)b = 0; return 0;
    case N_sched_getaffinity: if ((unsigned long)b < 4) return -L_EINVAL; memset((void*)c, 0, b); *(unsigned*)c = 1; return 4;
    case N_sched_setaffinity: case N_sched_setscheduler: case N_sched_setparam: case N_sched_getscheduler: return 0;
    case N_sched_getparam: *(int*)b = 0; return 0;
    case N_uname: {
      l_utsname* u = (l_utsname*)a;
      memset(u, 0, sizeof *u);
      strcpy(u->sysname, "Linux"); strcpy(u->nodename, "phone"); strcpy(u->release, "5.10.0"); strcpy(u->version, "#1"); strcpy(u->machine, "armv6l");
      return 0;
    }
    case N_ugetrlimit: { unsigned* l = (unsigned*)b; l[0] = l[1] = a == 7 ? 1024 : a == 3 ? VS_STACK_SLOT : ~0u; return 0; }
    case N_prlimit64: { if (d) { vsk_u64* l = (vsk_u64*)d; l[0] = l[1] = b == 7 ? 1024 : b == 3 ? VS_STACK_SLOT : ~0ull; } return 0; }
    case N_getrusage: { memset((void*)b, 0, 72); vsk_i64 t = vsk_port_thread_cpu_ns() / 1000; ((int*)b)[0] = (int)(t / 1000000); ((int*)b)[1] = (int)(t % 1000000); return 0; }
    case N_sysinfo: {
      VsMemory m;
      vsk_port_memory_info(&m);
      unsigned* s = (unsigned*)a;
      memset(s, 0, 64);
      s[0] = (unsigned)(vsk_port_monotonic_ns() / 1000000000); s[4] = m.total; s[5] = m.free; *((unsigned short*)s + 20) = 1; s[13] = 1;
      return 0;
    }
  }
  long r = vsk_files_call(n, a, b, c, d, e, f);
  if (r == -L_ENOSYS) {
    static unsigned char told[512 / 8];
    // (393, pwritev2: musl asks once, and takes pwrite then.)
    if (n >= 0 && n < 512 && n != 393 && !(told[n / 8] >> (n % 8) & 1)) { told[n / 8] |= 1 << (n % 8); vsk_logf("no call %ld\n", n); }
  }
  return r;
}
