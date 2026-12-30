/* Copyright 2026 The Venetium-symbian Authors. GPL-3.0 (see LICENSE).
 *
 * Loads the engine's image on Linux for ARM (qemu-arm -cpu arm1176) as
 * host/symbian does on a phone: the two parts away from where they were linked
 * and from each other, one function for all calls of the system. For trying
 * the engine without a phone.
 *
 *   qemu-arm -cpu arm1176 vsrun IMAGE [ARGUMENTS...]
 *
 * VSRUN_TRACE=1 writes every call that fails. VSRUN_KERNEL=own puts host/kernel,
 * what a phone's engine has, between the engine and Linux; VSRUN_FREE_MB is how
 * much memory it gives then. */
#define _GNU_SOURCE
#include <time.h>
#include <elf.h>
#include <errno.h>
#include <stdint.h>
#include <fcntl.h>
#include <linux/futex.h>
#include <sched.h>
#include <signal.h>
#include <ucontext.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/auxv.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <unistd.h>
#include "../../libc/vs_host.h"

static int trace;
static long raw(long n, long a, long b, long c, long d, long e, long f);
static long stack_of = -1;  /* VSRUN_STACKS=NUMBER: where that call comes from, 60 times after the script's "calls" */
static int stacks_left;
static unsigned* counts;  /* VSRUN_COUNTS: how often each call was made; the script's "calls" tells and begins anew */
void vsrun_tell_calls(void) {
  stacks_left = 60;
  { struct timespec u; char t[60]; clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &u); raw(SYS_write, 1, (long)t, snprintf(t, sizeof t, "processor: %ld ms\n", (long)(u.tv_sec * 1000 + u.tv_nsec / 1000000)), 0, 0, 0); }
  if (!counts) return;
  for (int n = 0; n < 0x6000; n++) { unsigned c = __sync_lock_test_and_set(&counts[n], 0); if (c > 20) { char t[60]; raw(SYS_write, 1, (long)t, snprintf(t, sizeof t, "calls: %d x %u\n", n, c), 0, 0, 0); } }
}
int vsk_init(void);
long vsk_stack_alloc(size_t size);
void vsk_adopt(uintptr_t slot);
void vsrun_app_start(void);
long vsrun_app_call(long n, long a, long b, long c, long d, long e, long f);
long (*vsrun_engine_call)(long, long, long, long, long, long, long);
long vsk_call(long n, long a, long b, long c, long d, long e, long f);

/* The engine's threads have no glibc behind them: nothing below may use what
 * keeps errno or locks. */
static long raw(long n, long a, long b, long c, long d, long e, long f) {
  register long r7 asm("r7") = n;
  register long r0 asm("r0") = a;
  register long r1 asm("r1") = b;
  register long r2 asm("r2") = c;
  register long r3 asm("r3") = d;
  register long r4 asm("r4") = e;
  register long r5 asm("r5") = f;
  asm volatile("svc 0" : "+r"(r0) : "r"(r7), "r"(r1), "r"(r2), "r"(r3), "r"(r4), "r"(r5) : "memory");
  return r0;
}

long vsrun_raw(long n, long a, long b, long c, long d, long e, long f) { return raw(n, a, b, c, d, e, f); }

long vsrun_clone(long flags, long sp, long ptid, long ctid, long fn, long arg);
asm(".text\n.global vsrun_clone\n.type vsrun_clone,%function\nvsrun_clone:\n"
    "  push {r4,r5,r7,lr}\n"
    "  ldr r4, [sp,#16]\n"      /* fn */
    "  ldr r5, [sp,#20]\n"      /* arg */
    "  str r4, [r1,#-8]!\n"
    "  str r5, [r1,#4]\n"
    "  mov r4, r3\n"            /* child_tidptr */
    "  mov r3, #0\n"
    "  mov r7, #120\n"
    "  svc 0\n"
    "  cmp r0, #0\n"
    "  popne {r4,r5,r7,pc}\n"
    "  pop {r1,r2}\n"
    "  mov fp, #0\n"
    "  mov r0, r2\n"
    "  blx r1\n"
    "  mov r7, #1\n"
    "  svc 0\n");
void vsrun_unmap_exit(long base, long size) __attribute__((noreturn));
asm(".text\n.global vsrun_unmap_exit\n.type vsrun_unmap_exit,%function\nvsrun_unmap_exit:\n"
    "  mov r7, #91\n  svc 0\n  mov r0, #0\n  mov r7, #1\n  svc 0\n");

static int is_error(long r) { return (unsigned long)r > -4096UL; }

static long stack_alloc(unsigned long size) {
  long p = raw(SYS_mmap2, 0, 2 * VS_STACK_SLOT, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
  if (is_error(p)) return p;
  unsigned long base = ((unsigned long)p + VS_STACK_SLOT - 1) & -VS_STACK_SLOT;
  if (base != (unsigned long)p) raw(SYS_munmap, p, base - p, 0, 0, 0, 0);
  unsigned long end = p + 2 * VS_STACK_SLOT;
  if (end != base + VS_STACK_SLOT) raw(SYS_munmap, base + VS_STACK_SLOT, end - base - VS_STACK_SLOT, 0, 0, 0, 0);
  size = (size + 4095) & -4096UL;
  raw(SYS_mprotect, base, 4096, PROT_READ | PROT_WRITE, 0, 0, 0);
  raw(SYS_mprotect, base + 8192, size - 8192, PROT_READ | PROT_WRITE, 0, 0, 0);
  ((unsigned long*)base)[1] = size;
  return base;
}

static long call(long n, long a, long b, long c, long d, long e, long f) {
  long r;
  if (n >= VS_SYS_APP && n < VS_SYS_APP + 256) return vsrun_app_call(n, a, b, c, d, e, f);
  switch (n) {
    case VS_SYS_stack_alloc:
      return stack_alloc(a);
    case VS_SYS_stack_free:
      return raw(SYS_munmap, a, VS_STACK_SLOT, 0, 0, 0, 0);
    case VS_SYS_thread_start:
      return vsrun_clone(CLONE_VM | CLONE_FS | CLONE_FILES | CLONE_SIGHAND | CLONE_THREAD | CLONE_SYSVSEM |
                             CLONE_PARENT_SETTID | CLONE_CHILD_CLEARTID,
                         b, d, e, a, c);
    case VS_SYS_exit_free:
      vsrun_unmap_exit(a, VS_STACK_SLOT);
    case VS_SYS_log:
      return raw(SYS_write, 2, a, b, 0, 0, 0);
    case VS_SYS_cacheflush:
      return raw(0xf0002, a, a + b, 0, 0, 0, 0);
    case VS_SYS_memory: {
      VsMemory* m = (VsMemory*)a;
      m->total = 256u << 20; m->free = 100u << 20; m->mapped = m->reserved = 0; m->address_space = 896u << 20;
      return 0;
    }
    case VS_SYS_decommit:
      return raw(SYS_madvise, a, b, MADV_DONTNEED, 0, 0, 0);
    case VS_SYS_commit:
      return raw(SYS_mprotect, a, b, PROT_READ | PROT_WRITE, 0, 0, 0);
    case VS_SYS_scrolling:
    case VS_SYS_memory_tell:
      return 0;
    case VS_SYS_idle:
    case VS_SYS_resolve:
      return -ENOSYS;
    case SYS_rt_sigaction:  /* (crash() stays) */
      return 0;
    case SYS_mmap2:
      d &= ~VS_MAP_CODE;
      break;
    default:
      if (n >= 0xf0000) return -ENOSYS;
  }
  r = raw(n, a, b, c, d, e, f);
  if (trace && is_error(r)) {
    char t[96]; int k = 0; long v[2] = {n, -r};
    for (int i = 0; i < 2; i++) {
      char u[12]; int j = 0; unsigned long x = v[i];
      do u[j++] = '0' + x % 10; while (x /= 10);
      while (j) t[k++] = u[--j];
      t[k++] = i ? '\n' : ' ';
    }
    raw(SYS_write, 2, (long)"vsrun: failed ", 14, 0, 0, 0);
    raw(SYS_write, 2, (long)t, k, 0, 0, 0);
  }
  return r;
}

static long own(long n, long a, long b, long c, long d, long e, long f) {
  if (n >= VS_SYS_APP && n < VS_SYS_APP + 256) return vsrun_app_call(n, a, b, c, d, e, f);
  if (n == stack_of && stacks_left > 0) { __sync_sub_and_fetch(&stacks_left, 1); raw(SYS_tkill, raw(SYS_gettid, 0, 0, 0, 0, 0, 0), SIGUSR1, 0, 0, 0, 0); }
  if (counts && (unsigned long)n < 0x6000) __sync_fetch_and_add(&counts[n], 1);
  long r = vsk_call(n, a, b, c, d, e, f);
  if (trace && is_error(r) && r != -EAGAIN && r != -ETIMEDOUT) { char t[80]; raw(SYS_write, 2, (long)t, snprintf(t, sizeof t, "vsrun: failed %ld %ld (%lx %lx %lx)\n", n, -r, a, b, c), 0, 0, 0); }
  return r;
}

static unsigned code_from, code_size; static char* code_at; static unsigned data_from, data_size; static char* data_at;
static unsigned linked(unsigned a) {
  if (a - (unsigned)code_at < code_size) return a - (unsigned)code_at + code_from;
  if (a - (unsigned)data_at < data_size) return a - (unsigned)data_at + data_from;
  return 0;
}
/* Addresses as the image was linked: tools/where.py names them. */
/* SIGUSR1 to a thread (tools/threads.sh): where it is, and it goes on. */
static void where(int signal, siginfo_t* info, void* context) {
  char t[3000];
  mcontext_t* m = &((ucontext_t*)context)->uc_mcontext;
  int n = snprintf(t, sizeof t, "THREAD %ld\nWHERE %x %x", syscall(SYS_gettid), linked(m->arm_pc), linked(m->arm_lr)), told = 0;
  unsigned* p = (unsigned*)m->arm_sp;
  /* (As far as the stack goes: a page the kernel cannot read is its end.) */
  for (int k = 0; k < 6000 && told < 60; p++, k++) {
    if ((k == 0 || !((unsigned)p & 4095)) && raw(SYS_access, (long)p, 0, 0, 0, 0, 0) == -EFAULT) break;
    unsigned v = linked(*p); if (v && v - code_from < code_size) { n += snprintf(t + n, sizeof t - n, " %x", v); told++; } }
  t[n++] = '\n';
  raw(SYS_write, 2, (long)t, n, 0, 0, 0);
}
static void crash(int signal, siginfo_t* info, void* context) {
  static char t[8192];
  mcontext_t* m = &((ucontext_t*)context)->uc_mcontext;
  unsigned r[16] = {m->arm_r0, m->arm_r1, m->arm_r2, m->arm_r3, m->arm_r4, m->arm_r5, m->arm_r6, m->arm_r7, m->arm_r8, m->arm_r9, m->arm_r10, m->arm_fp, m->arm_ip, m->arm_sp, m->arm_lr, m->arm_pc};
  int n = snprintf(t, sizeof t, "\nCRASH signal %d at %p\nregs", signal, info->si_addr);
  for (int i = 0; i < 16; i++) n += snprintf(t + n, sizeof t - n, " %x", r[i]);
  n += snprintf(t + n, sizeof t - n, "\nWHERE %x %x", linked(r[15]), linked(r[14]));
  unsigned slot = r[13] & -VS_STACK_SLOT, end = slot + ((unsigned*)slot)[1];
  for (unsigned* p = (unsigned*)(r[13] & ~3u); (unsigned)p < end && n < 6000; p++)
    if (*p - (unsigned)code_at < code_size) n += snprintf(t + n, sizeof t - n, " %x", linked(*p));
  n += snprintf(t + n, sizeof t - n, "\n");
  raw(SYS_write, 2, (long)t, n, 0, 0, 0);
  raw(SYS_exit_group, 139, 0, 0, 0, 0, 0);
}

static void die(const char* what) { fprintf(stderr, "vsrun: %s\n", what); exit(127); }

static void enter(const VsStart* start, VsEntry entry, long sp) __attribute__((noreturn));
static void enter(const VsStart* start, VsEntry entry, long sp) {
  asm volatile("mov r0, %0\n mov r4, %1\n mov sp, %2\n mov fp, #0\n blx r4\n" : : "r"(start), "r"(entry), "r"(sp) : "r0", "r4");
  __builtin_unreachable();
}

int main(int argc, char** argv, char** envp) {
  if (argc < 2) die("vsrun IMAGE [ARGUMENTS...]");
  trace = getenv("VSRUN_TRACE") != NULL;
  if (getenv("VSRUN_STACKS")) stack_of = atoi(getenv("VSRUN_STACKS"));
  if (getenv("VSRUN_COUNTS")) counts = calloc(0x6000, sizeof *counts);
  int fd = open(argv[1], O_RDONLY);
  struct stat st;
  if (fd < 0 || fstat(fd, &st)) die("no image");
  char* file = mmap(NULL, st.st_size, PROT_READ, MAP_PRIVATE, fd, 0);
  Elf32_Ehdr* eh = (Elf32_Ehdr*)file;
  Elf32_Phdr* ph = (Elf32_Phdr*)(file + eh->e_phoff);
  struct { unsigned from, to; char* at; } part[2];
  int parts = 0;
  static VsStart start;
  Elf32_Phdr* tls = NULL;
  for (int i = 0; i < eh->e_phnum; i++) {
    if (ph[i].p_type == PT_TLS) tls = &ph[i];
    if (ph[i].p_type != PT_LOAD) continue;
    if (parts == 2) die("more than two parts");
    unsigned from = ph[i].p_vaddr & -4096u, to = (ph[i].p_vaddr + ph[i].p_memsz + 4095) & -4096u;
    char* at = mmap(NULL, to - from, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (at == MAP_FAILED) die("no room");
    if (ph[i].p_filesz) {
      unsigned o = ph[i].p_vaddr - from;
      if (mmap(at, o + ph[i].p_filesz, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_FIXED, fd, ph[i].p_offset - o) == MAP_FAILED) die("cannot map");
      if (ph[i].p_memsz > ph[i].p_filesz) memset(at + o + ph[i].p_filesz, 0, (4096 - ((o + ph[i].p_filesz) & 4095)) & 4095);
    }
    part[parts].from = from; part[parts].to = to; part[parts].at = at; parts++;
  }
#define AT(v) ({ unsigned v_ = (v); char* p_ = NULL; for (int k = 0; k < parts; k++) if (v_ >= part[k].from && v_ < part[k].to) p_ = part[k].at + (v_ - part[k].from); if (!p_) { fprintf(stderr, "vsrun: %x is in no part\n", v_); exit(127); } p_; })
  Elf32_Shdr* sh = (Elf32_Shdr*)(file + eh->e_shoff);
  unsigned moved = 0;
  for (int i = 0; i < eh->e_shnum; i++) {
    if (sh[i].sh_type != SHT_REL || !(sh[i].sh_flags & SHF_ALLOC)) continue;
    Elf32_Rel* r = (Elf32_Rel*)(file + sh[i].sh_offset);
    for (unsigned k = 0; k < sh[i].sh_size / sizeof *r; k++) {
      if (ELF32_R_TYPE(r[k].r_info) != R_ARM_RELATIVE) die("a relocation that is not R_ARM_RELATIVE");
      unsigned* where = (unsigned*)AT(r[k].r_offset);
      // (0: a weak reference to what is not there.)
      if (*where) { *where = (unsigned)AT(*where); moved++; }
    }
  }
  for (int k = 0; k < parts; k++)
    if (k == 0) mprotect(part[k].at, part[k].to - part[k].from, PROT_READ | PROT_EXEC);
  code_from = part[0].from; code_size = part[0].to - part[0].from; code_at = part[0].at;
  data_from = part[1].from; data_size = part[1].to - part[1].from; data_at = part[1].at;
  static char signal_stack[65536];
  stack_t ss = {.ss_sp = signal_stack, .ss_size = sizeof signal_stack};
  sigaltstack(&ss, NULL);
  struct sigaction sa = {.sa_sigaction = crash, .sa_flags = SA_SIGINFO | SA_ONSTACK};
  static const int kSignals[] = {SIGSEGV, SIGBUS, SIGILL, SIGTRAP, SIGFPE, SIGABRT};
  for (unsigned i = 0; i < sizeof kSignals / sizeof *kSignals; i++) sigaction(kSignals[i], &sa, NULL);
  struct sigaction st1 = {.sa_sigaction = where, .sa_flags = SA_SIGINFO | SA_ONSTACK | SA_RESTART};
  sigaction(SIGUSR1, &st1, NULL);
  if (trace) fprintf(stderr, "vsrun: code at %p, data at %p, %u addresses moved\n", (void*)part[0].at, (void*)part[1].at, moved);

  int envc = 0; while (envp[envc]) envc++;
  long* args = calloc(argc + envc + 32, sizeof(long)), *p = args;
  *p++ = argc - 1;
  for (int i = 1; i < argc; i++) *p++ = (long)argv[i];
  *p++ = 0;
  for (int i = 0; i < envc; i++) *p++ = (long)envp[i];
  *p++ = 0;
  static const unsigned long keep[] = {AT_PAGESZ, AT_HWCAP, AT_CLKTCK, AT_RANDOM, AT_UID, AT_EUID, AT_GID, AT_EGID, AT_SECURE};
  for (unsigned i = 0; i < sizeof keep / sizeof *keep; i++) { *p++ = keep[i]; *p++ = getauxval(keep[i]); }
  *p++ = 0; *p++ = 0;
  start.version = VS_HOST_VERSION; start.syscall = call; start.arguments = args;
  if (tls && tls->p_memsz) {
    start.tls_image = tls->p_filesz ? AT(tls->p_vaddr) : part[0].at + (tls->p_vaddr & (tls->p_align - 1));
    start.tls_file_size = tls->p_filesz; start.tls_size = tls->p_memsz; start.tls_align = tls->p_align;
  }
  const char* kernel = getenv("VSRUN_KERNEL");
  long stack;
  if (kernel && !strcmp(kernel, "own")) {
    start.syscall = own;
    if (vsk_init() < 0) die("no kernel");
    static char here[1024];
    if (getcwd(here, sizeof here)) vsk_call(SYS_chdir, (long)here, 0, 0, 0, 0, 0);
    stack = vsk_stack_alloc(512 << 10);
    if (!is_error(stack)) vsk_adopt(stack);
  } else {
    stack = stack_alloc(512 << 10);
  }
  if (is_error(stack)) die("no stack");
  vsrun_engine_call = start.syscall;
  vsrun_app_start();
  enter(&start, (VsEntry)AT(eh->e_entry), stack + (512 << 10) - 64);
}
