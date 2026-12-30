// Copyright 2026 The Venetium-symbian Authors. GPL-3.0 (see LICENSE).
//
// What host/kernel needs of a system, of Linux' raw calls: for trying the
// kernel that a phone gets, with the engine on top of it, on a PC. As strict as
// Symbian: memory that was not asked for is not there.

#include <fcntl.h>
#include <linux/futex.h>
#include <sched.h>
#include <stdlib.h>
#include <string.h>
#include <sys/epoll.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <time.h>
#include "../kernel/linux_abi.h"
#include "../kernel/vsk.h"

extern "C" long vsrun_raw(long n, long a, long b, long c, long d, long e, long f);
extern "C" long vsrun_clone(long flags, long sp, long ptid, long ctid, long fn, long arg);
#define RAW(n, ...) RAW_(n, ##__VA_ARGS__, 0, 0, 0, 0, 0, 0)
#define RAW_(n, a, b, c, d, e, f, ...) vsrun_raw(n, (long)(a), (long)(b), (long)(c), (long)(d), (long)(e), (long)(f))

unsigned g_ram_total = 256u << 20, g_ram_free = 110u << 20;  // an N8's
static unsigned g_backed;
static uintptr_t g_code_base;

static bool Failed(long r) { return (unsigned long)r > -4096UL; }

int vsk_port_memory(VskRange* data, VskRange* code) {
  if (const char* s = getenv("VSRUN_FREE_MB")) g_ram_free = (unsigned)atoi(s) << 20;
  vsk_memory_trace = getenv("VSRUN_MAPS") != NULL;
  for (size_t mb = 768; mb >= 256; mb -= 64) {
    long p = RAW(SYS_mmap2, 0, mb << 20, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
    if (Failed(p)) continue;
    data->base = p; data->size = mb << 20;
    p = RAW(SYS_mmap2, 0, 32 << 20, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
    code->base = g_code_base = p; code->size = Failed(p) ? 0 : 32 << 20;
    return 0;
  }
  return -L_ENOMEM;
}

int vsk_port_commit(uintptr_t at, size_t size) {
  if (__sync_add_and_fetch(&g_backed, size) > g_ram_free) { __sync_sub_and_fetch(&g_backed, size); return -L_ENOMEM; }
  return RAW(SYS_mprotect, at, size, PROT_READ | PROT_WRITE);
}
int vsk_port_decommit(uintptr_t at, size_t size) {
  __sync_sub_and_fetch(&g_backed, size);
  return Failed(RAW(SYS_mmap2, at, size, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE | MAP_FIXED, -1, 0)) ? -L_EINVAL : 0;
}
int vsk_port_code_grow(size_t size) {
  // (What is past it is no memory any more, as on a phone: who still uses it falls.)
  static size_t before;
  if (size < before) RAW(SYS_mmap2, g_code_base + size, before - size, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE | MAP_FIXED, -1, 0);
  before = size;
  return size ? RAW(SYS_mprotect, g_code_base, size, PROT_READ | PROT_WRITE | PROT_EXEC) : 0;
}
void vsk_port_cacheflush(uintptr_t at, size_t size) { RAW(0xf0002, at, at + size, 0); }
int vsk_port_page_state(uintptr_t at) { unsigned char in = 0; return Failed(RAW(SYS_mincore, at, 4096, (long)&in)) ? 0 : in & 1; }
void vsk_port_memory_info(VsMemory* m) { m->total = g_ram_total; m->free = g_ram_free - g_backed; }

static long FutexCall(volatile int* at, int op, int value, const l_timespec64* t = NULL) { return RAW(N_futex_time64, at, op | FUTEX_PRIVATE_FLAG, value, t); }
void vsk_port_lock_init(VskLock* l) { memset(l, 0, sizeof *l); }
void vsk_port_lock(VskLock* l) {
  volatile int* w = (int*)l->word;
  int c = __sync_val_compare_and_swap(w, 0, 1);
  if (!c) return;
  if (c != 2) c = __atomic_exchange_n(w, 2, __ATOMIC_SEQ_CST);
  while (c) { FutexCall(w, FUTEX_WAIT, 2); c = __atomic_exchange_n(w, 2, __ATOMIC_SEQ_CST); }
}
void vsk_port_unlock(VskLock* l) { volatile int* w = (int*)l->word; if (__atomic_exchange_n(w, 0, __ATOMIC_SEQ_CST) == 2) FutexCall(w, FUTEX_WAKE, 1); }

int vsk_port_sem_init(VskSem* s) { memset(s, 0, sizeof *s); return 0; }
void vsk_port_sem_free(VskSem*) {}
int vsk_port_sem_wait(VskSem* s, vsk_i64 us) {
  volatile int* w = (int*)s->word;
  vsk_i64 end = us < 0 ? 0 : vsk_port_monotonic_ns() + us * 1000;
  for (;;) {
    int n = *w;
    if (n > 0) { if (__sync_bool_compare_and_swap(w, n, n - 1)) return 1; continue; }
    if (us < 0) { FutexCall(w, FUTEX_WAIT, 0); continue; }
    vsk_i64 left = end - vsk_port_monotonic_ns();
    if (left <= 0) return 0;
    l_timespec64 t = {left / 1000000000, left % 1000000000};
    FutexCall(w, FUTEX_WAIT, 0, &t);
  }
}
void vsk_port_sem_post(VskSem* s) { volatile int* w = (int*)s->word; __sync_fetch_and_add(w, 1); FutexCall(w, FUTEX_WAKE, 1); }

static vsk_i64 Now(int clock) { l_timespec64 t; RAW(N_clock_gettime64, clock, &t); return t.tv_sec * 1000000000ll + t.tv_nsec; }
vsk_i64 vsk_port_monotonic_ns() { return Now(CLOCK_MONOTONIC); }
vsk_i64 vsk_port_realtime_ns() { return Now(CLOCK_REALTIME); }
vsk_i64 vsk_port_thread_cpu_ns() { return Now(CLOCK_THREAD_CPUTIME_ID); }
void vsk_port_random(void* to, size_t size) { char* p = (char*)to; while (size) { long r = RAW(SYS_getrandom, p, size, 0); if (r > 0) { p += r; size -= r; } } }
void vsk_port_log(const char* text, size_t size) { RAW(SYS_write, 2, text, size); }

static void Thread(void* argument) { vsk_thread_main(argument); }
static struct { volatile int busy; char* stack; } g_stacks[512];
struct Start { void* argument; };
int vsk_port_thread_start(void* argument) {
  // A small stack for the way in and out, used again once its thread is gone.
  for (int i = 0; i < 512; i++) {
    if (!__sync_bool_compare_and_swap(&g_stacks[i].busy, 0, -1)) continue;
    if (!g_stacks[i].stack) g_stacks[i].stack = (char*)RAW(SYS_mmap2, 0, 16384, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    long r = vsrun_clone(CLONE_VM | CLONE_FS | CLONE_FILES | CLONE_SIGHAND | CLONE_THREAD | CLONE_SYSVSEM | CLONE_CHILD_CLEARTID,
                         (long)g_stacks[i].stack + 16384, 0, (long)&g_stacks[i].busy, (long)Thread, (long)argument);
    if (Failed(r)) { g_stacks[i].busy = 0; return r; }
    return 0;
  }
  return -L_EAGAIN;
}
void vsk_port_thread_name(int, const char*) {}
void vsk_port_thread_priority(int, int) {}
void vsk_port_scrolling(int) {}
long vsk_port_idle_ms() { return -L_ENOSYS; }
void vsk_port_exit(int status) { for (;;) RAW(SYS_exit_group, status); }

int vsk_port_open(const char* path, int flags, intptr_t* handle, int* directory) {
  long fd = RAW(SYS_open, path, flags | O_CLOEXEC, 0644);
  if (Failed(fd)) return fd;
  l_stat64 st;
  RAW(SYS_fstat64, fd, &st);
  *directory = S_ISDIR(st.st_mode);
  *handle = fd;
  return 0;
}
void vsk_port_close(intptr_t h) { RAW(SYS_close, h); }
int vsk_port_pread(intptr_t h, void* to, size_t size, vsk_i64 at) { return RAW(SYS_pread64, h, to, size, 0, (unsigned)at, (unsigned)(at >> 32)); }
int vsk_port_pwrite(intptr_t h, const void* from, size_t size, vsk_i64 at) { return RAW(SYS_pwrite64, h, from, size, 0, (unsigned)at, (unsigned)(at >> 32)); }
static void Fill(const l_stat64& st, VskStat* s) { s->size = st.st_size; s->mtime_ns = st.mtime_ * 1000000000ll + st.mtime_nsec; s->directory = S_ISDIR(st.st_mode); s->read_only = !(st.st_mode & 0200); }
int vsk_port_fstat(intptr_t h, VskStat* s) { l_stat64 st; long r = RAW(SYS_fstat64, h, &st); if (!r) Fill(st, s); return r; }
int vsk_port_stat(const char* path, VskStat* s) { l_stat64 st; long r = RAW(SYS_stat64, path, &st); if (!r) Fill(st, s); return r; }
int vsk_port_truncate(intptr_t h, vsk_i64 size) { return RAW(SYS_ftruncate64, h, 0, (unsigned)size, (unsigned)(size >> 32)); }
int vsk_port_fsync(intptr_t h) { return RAW(SYS_fsync, h); }
int vsk_port_unlink(const char* path, int directory) { return RAW(SYS_unlinkat, AT_FDCWD, path, directory ? AT_REMOVEDIR : 0); }
int vsk_port_rename(const char* from, const char* to) { return RAW(SYS_rename, from, to); }
int vsk_port_mkdir(const char* path) { return RAW(SYS_mkdir, path, 0755); }
int vsk_port_readdir(intptr_t dir, int index, char* name, size_t room, int* directory) {
  static __attribute__((aligned(8))) char data[32768];
  static VskLock lock;
  VskGuard guard(&lock);
  unsigned long long at;
  RAW(SYS__llseek, dir, 0, 0, &at, 0);
  for (;;) {
    long n = RAW(SYS_getdents64, dir, data, sizeof data);
    if (n <= 0) return n;
    for (long i = 0; i < n; i += *(unsigned short*)(data + i + 16)) {
      const char* s = data + i + 19;
      if (!strcmp(s, ".") || !strcmp(s, "..") || index--) continue;
      if (strlen(s) >= room) return -L_ENAMETOOLONG;
      strcpy(name, s);
      *directory = data[i + 18] == 4;
      return 1;
    }
  }
}
int vsk_port_volume(const char*, vsk_i64* size, vsk_i64* free) { *size = 512ll << 20; *free = 200ll << 20; return 0; }

// ---- sockets: one thread waits for all of them ----------------------------------------------

struct Socket { int fd; void* cookie; volatile unsigned watched; volatile int gone, added; };
static int g_epoll = -1;
static VskLock g_socket_lock;
static void Reactor(void*) {
  for (;;) {
    epoll_event e[16];
    long n = RAW(SYS_epoll_wait, g_epoll, e, 16, -1);
    for (long i = 0; i < n; i++) {
      Socket* s = (Socket*)e[i].data.ptr;
      void* cookie = NULL;
      unsigned mask = e[i].events & (EPOLLIN | EPOLLOUT | EPOLLERR | EPOLLHUP | EPOLLRDHUP);
      vsk_port_lock(&g_socket_lock);
      if (!s->gone) { cookie = s->cookie; s->watched &= ~mask; if (s->watched) { epoll_event w; w.events = s->watched | EPOLLONESHOT; w.data.ptr = s; RAW(SYS_epoll_ctl, g_epoll, EPOLL_CTL_MOD, s->fd, &w); } }
      if (cookie) vsk_socket_ready(cookie, mask);
      vsk_port_unlock(&g_socket_lock);
    }
  }
}
static int Adopt(int fd, void* cookie, intptr_t* handle) {
  vsk_port_lock(&g_socket_lock);
  if (g_epoll < 0) {
    g_epoll = RAW(SYS_epoll_create1, EPOLL_CLOEXEC);
    char* stack = (char*)RAW(SYS_mmap2, 0, 65536, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    vsrun_clone(CLONE_VM | CLONE_FS | CLONE_FILES | CLONE_SIGHAND | CLONE_THREAD | CLONE_SYSVSEM, (long)stack + 65536, 0, 0, (long)Reactor, 0);
  }
  vsk_port_unlock(&g_socket_lock);
  Socket* s = (Socket*)vsk_alloc(sizeof(Socket));
  s->fd = fd; s->cookie = cookie; s->watched = 0; s->gone = 0; s->added = 0;
  *handle = (intptr_t)s;
  return 0;
}
#define S(h) (((Socket*)(h))->fd)
int vsk_port_socket(int family, int type, int protocol, void* cookie, intptr_t* handle) { long fd = RAW(SYS_socket, family, type | SOCK_NONBLOCK | SOCK_CLOEXEC, protocol); return Failed(fd) ? fd : Adopt(fd, cookie, handle); }
void vsk_port_socket_close(intptr_t h) {  // (its small record is left: the reactor may hold it)
  Socket* s = (Socket*)h;
  VskGuard guard(&g_socket_lock);
  s->gone = 1; RAW(SYS_close, s->fd);
}
int vsk_port_connect(intptr_t s, const void* address, unsigned size) { return RAW(SYS_connect, S(s), address, size); }
int vsk_port_bind(intptr_t s, const void* address, unsigned size) { return RAW(SYS_bind, S(s), address, size); }
int vsk_port_listen(intptr_t s, int backlog) { return RAW(SYS_listen, S(s), backlog); }
int vsk_port_accept(intptr_t s, void* cookie, intptr_t* handle) { long fd = RAW(SYS_accept4, S(s), 0, 0, SOCK_NONBLOCK | SOCK_CLOEXEC); return Failed(fd) ? fd : Adopt(fd, cookie, handle); }
int vsk_port_recv(intptr_t s, void* to, size_t size, int flags, void* from, unsigned* n) { return RAW(SYS_recvfrom, S(s), to, size, flags, from, n); }
int vsk_port_send(intptr_t s, const void* from, size_t size, int flags, const void* to, unsigned n) { return RAW(SYS_sendto, S(s), from, size, flags | MSG_NOSIGNAL, to, n); }
int vsk_port_shutdown(intptr_t s, int how) { return RAW(SYS_shutdown, S(s), how); }
int vsk_port_sockname(intptr_t s, int peer, void* address, unsigned* size) { return RAW(peer ? SYS_getpeername : SYS_getsockname, S(s), address, size); }
int vsk_port_setsockopt(intptr_t s, int level, int name, const void* v, unsigned n) { return RAW(SYS_setsockopt, S(s), level, name, v, n); }
int vsk_port_getsockopt(intptr_t s, int level, int name, void* v, unsigned* n) { return RAW(SYS_getsockopt, S(s), level, name, v, n); }
void vsk_port_socket_watch(intptr_t h, unsigned mask) {
  Socket* s = (Socket*)h;
  // (g_lock of files.cpp is held here, and the reactor takes them the other way
  // round: so no lock of ours, and what changes meanwhile is told twice.)
  unsigned all = __sync_or_and_fetch(&s->watched, mask);
  epoll_event w; w.events = all | EPOLLONESHOT; w.data.ptr = s;
  // (Only now: Linux tells of a socket that has not connected yet that it is
  // hung up, asked or not.)
  RAW(SYS_epoll_ctl, g_epoll, __sync_lock_test_and_set(&s->added, 1) ? EPOLL_CTL_MOD : EPOLL_CTL_ADD, s->fd, &w);
}
int vsk_port_resolve(const char*, void*, int) { return -L_ENOSYS; }
