/* Copyright 2026 The Venetium-symbian Authors. GPL-3.0 (see LICENSE).
 *
 * The system the engine sees: memory, threads' waiting, file descriptors, as
 * Linux has them, made of the few things below, which host/symbian makes of
 * EUSER, EFSRV and ESOCK, and host/qemu of Linux' own calls (so that the same
 * code can be tried without a phone).
 *
 * All functions return 0 or more, or Linux' error negated. */
#ifndef VSK_H_
#define VSK_H_

#include <stddef.h>
#include <stdint.h>
#include "../../libc/vs_host.h"

typedef long long vsk_i64;
typedef unsigned long long vsk_u64;

/* ---- what a system gives (vsk_port_*) ------------------------------------- */

extern "C" {

/* Memory: one range of addresses for data, of which any pages can be backed,
 * and one for generated code, which grows from its start only. */
struct VskRange {
  uintptr_t base;
  size_t size;
};
int vsk_port_memory(VskRange* data, VskRange* code);
int vsk_port_commit(uintptr_t at, size_t size); /* zeroed pages */
int vsk_port_decommit(uintptr_t at, size_t size);
int vsk_port_code_grow(size_t size); /* the code's range is backed up to here */
void vsk_port_cacheflush(uintptr_t at, size_t size);
void vsk_port_memory_info(VsMemory* info);
/* What a page of the data's range is just now, for the log, in the system's own
 * words; negative: it does not say. */
int vsk_port_page_state(uintptr_t at);

/* A lock for short moments, and a semaphore. Both are made in place. */
struct VskLock { long word[4]; };
struct VskSem { long word[4]; };
void vsk_port_lock_init(VskLock*);
void vsk_port_lock(VskLock*);
void vsk_port_unlock(VskLock*);
int vsk_port_sem_init(VskSem*);
void vsk_port_sem_free(VskSem*);
/* `us` < 0: for as long as it takes. Returns 0 if the time ran out, else 1. */
int vsk_port_sem_wait(VskSem*, vsk_i64 us);
void vsk_port_sem_post(VskSem*);

vsk_i64 vsk_port_monotonic_ns(void);
vsk_i64 vsk_port_realtime_ns(void);
vsk_i64 vsk_port_thread_cpu_ns(void);
void vsk_port_random(void* to, size_t size);
void vsk_port_log(const char* text, size_t size);

/* A thread that calls vsk_thread_main(argument) on a small stack of the
 * system's own. */
int vsk_port_thread_start(void* argument);
void vsk_port_thread_name(int tid, const char* name);  /* for logs */
void vsk_port_thread_priority(int tid, int nice);
void vsk_port_scrolling(int on);  /* VS_SYS_scrolling */
long vsk_port_idle_ms(void);      /* VS_SYS_idle */
void vsk_port_exit(int status) __attribute__((noreturn));

/* Files, by names of the system's own. A handle is any number. */
struct VskStat {
  vsk_i64 size;
  vsk_i64 mtime_ns;
  int directory;
  int read_only;
};
int vsk_port_open(const char* path, int flags, intptr_t* handle, int* directory);
void vsk_port_close(intptr_t handle);
int vsk_port_pread(intptr_t handle, void* to, size_t size, vsk_i64 at);
int vsk_port_pwrite(intptr_t handle, const void* from, size_t size, vsk_i64 at);
int vsk_port_fstat(intptr_t handle, VskStat* st);
int vsk_port_stat(const char* path, VskStat* st);
int vsk_port_truncate(intptr_t handle, vsk_i64 size);
int vsk_port_fsync(intptr_t handle);
int vsk_port_unlink(const char* path, int directory);
int vsk_port_rename(const char* from, const char* to);
int vsk_port_mkdir(const char* path);
/* One entry of a directory; 0 at its end. `index` counts from 0. */
int vsk_port_readdir(intptr_t dir, int index, char* name, size_t room, int* directory);
int vsk_port_volume(const char* path, vsk_i64* size, vsk_i64* free);

/* Sockets, all non-blocking. When one gets ready for something it has not been
 * ready for (it said -EAGAIN), vsk_socket_ready(cookie, mask) is called, from any
 * thread. Addresses are Linux' sockaddr. */
int vsk_port_socket(int family, int type, int protocol, void* cookie, intptr_t* handle);
void vsk_port_socket_close(intptr_t s);
int vsk_port_connect(intptr_t s, const void* address, unsigned size);
int vsk_port_bind(intptr_t s, const void* address, unsigned size);
int vsk_port_listen(intptr_t s, int backlog);
int vsk_port_accept(intptr_t s, void* cookie, intptr_t* handle);
int vsk_port_recv(intptr_t s, void* to, size_t size, int flags, void* from, unsigned* from_size);
int vsk_port_send(intptr_t s, const void* from, size_t size, int flags, const void* to, unsigned to_size);
int vsk_port_shutdown(intptr_t s, int how);
int vsk_port_sockname(intptr_t s, int peer, void* address, unsigned* size);
int vsk_port_setsockopt(intptr_t s, int level, int name, const void* value, unsigned size);
int vsk_port_getsockopt(intptr_t s, int level, int name, void* value, unsigned* size);
/* Tell of readiness for these (EPOLLIN, EPOLLOUT) once it is there. */
void vsk_port_socket_watch(intptr_t s, unsigned mask);

/* The addresses (sockaddr_in) of a name: how many there are, or an error;
 * -ENOSYS where the libc is to find out itself. */
int vsk_port_resolve(const char* name, void* addresses, int most);

/* ---- what is made of it (kernel.cpp, memory.cpp, files.cpp) -------------------- */

int vsk_init(void);
/* A stack slot for the calling thread's or a new thread's engine code. */
long vsk_stack_alloc(size_t size);
void vsk_stack_free(uintptr_t slot);
void vsk_thread_main(void* argument);
void vsk_adopt(uintptr_t slot); /* the first thread's */
long vsk_call(long n, long a, long b, long c, long d, long e, long f);
void vsk_socket_ready(void* cookie, unsigned mask);
void vsk_logf(const char* format, ...) __attribute__((format(printf, 1, 2)));

} /* extern "C" */

/* ---- between the parts ------------------------------------------------------------ */

struct VskThread {
  int tid;
  VskSem sem; /* only its own thread waits for it */
  /* futex and epoll: what it waits for now */
  VskThread* next;
  uintptr_t futex;
  unsigned futex_bits;
  int queued;
  /* start */
  int (*fn)(void*);
  void* arg;
  uintptr_t sp;
  int* clear_tid;
  void* native; /* the port's */
  /* the call it is in (-1: none), and where its stack was then */
  long call;
  uintptr_t call_sp;
  uintptr_t native_sp;
};

/* The calling thread's: the third word of its stack's slot. */
static inline VskThread* vsk_self(void) {
  uintptr_t sp = (uintptr_t)__builtin_frame_address(0);
  return ((VskThread**)(sp & -(uintptr_t)VS_STACK_SLOT))[2];
}

struct VskGuard {
  explicit VskGuard(VskLock* l) : lock(l) { vsk_port_lock(l); }
  ~VskGuard() { vsk_port_unlock(lock); }
  VskLock* lock;
};

void* vsk_alloc(size_t size);
void vsk_free(void* p);

int vsk_memory_init(void);
long vsk_mmap(uintptr_t at, size_t size, int prot, int flags, int fd, vsk_i64 offset);
long vsk_munmap(uintptr_t at, size_t size);
long vsk_mprotect(uintptr_t at, size_t size, int prot);
long vsk_madvise(uintptr_t at, size_t size, int advice);
long vsk_mremap(uintptr_t at, size_t size, size_t new_size, int flags, uintptr_t to);
void vsk_memory_count(VsMemory* info);
void vsk_memory_tell(void);
extern bool vsk_memory_trace;  /* the log has every page backed and given back (VSRUN_MAPS) */

/* Memory that several mappings share: a memfd's, which in one process is one
 * range of addresses for all of them. */
struct VskShared {
  uintptr_t at;
  size_t size;  /* as ftruncate set it */
  size_t room;  /* pages it holds addresses for */
  int count;    /* the descriptor and the mappings */
};
VskShared* vsk_fd_shared(int fd);
/* The name of a font's file that is open for reading only, into `to`; else false. */
bool vsk_fd_font(int fd, char* to, size_t room);
void vsk_shared_drop(VskShared* shared);
void vsk_shared_free_pages(VskShared* shared);
long vsk_decommit(uintptr_t at, size_t size);
int vsk_shared_resize(VskShared* shared, size_t size);

int vsk_files_init(void);
/* -ENOSYS where the call is none of files'. */
long vsk_files_call(long n, long a, long b, long c, long d, long e, long f);
long vsk_fd_pread(int fd, void* to, size_t size, vsk_i64 at);

#endif /* VSK_H_ */
