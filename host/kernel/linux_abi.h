/* Copyright 2026 The Venetium-symbian Authors. GPL-3.0 (see LICENSE).
 * Numbers and structures of Linux for 32-bit ARM (EABI) that the engine's libc
 * was built with. The system's own headers have others. */
#ifndef VSK_LINUX_ABI_H_
#define VSK_LINUX_ABI_H_
#include <stdint.h>

enum {
  L_EPERM = 1, L_ENOENT = 2, L_EINTR = 4, L_EIO = 5, L_EBADF = 9, L_EAGAIN = 11,
  L_ENOMEM = 12, L_EACCES = 13, L_EFAULT = 14, L_EBUSY = 16, L_EEXIST = 17,
  L_EXDEV = 18, L_ENOTDIR = 20, L_EISDIR = 21, L_EINVAL = 22, L_ENFILE = 23,
  L_EMFILE = 24, L_ENOTTY = 25, L_EFBIG = 27, L_ENOSPC = 28, L_ESPIPE = 29, L_EROFS = 30,
  L_EPIPE = 32, L_ERANGE = 34, L_ENAMETOOLONG = 36, L_ENOSYS = 38,
  L_ENOTEMPTY = 39, L_ENOTSOCK = 88, L_EDESTADDRREQ = 89, L_EMSGSIZE = 90,
  L_EPROTOTYPE = 91, L_ENOPROTOOPT = 92, L_EPROTONOSUPPORT = 93,
  L_EOPNOTSUPP = 95, L_EAFNOSUPPORT = 97, L_EADDRINUSE = 98,
  L_EADDRNOTAVAIL = 99, L_ENETDOWN = 100, L_ENETUNREACH = 101,
  L_ECONNABORTED = 103, L_ECONNRESET = 104, L_ENOBUFS = 105, L_EISCONN = 106,
  L_ENOTCONN = 107, L_ETIMEDOUT = 110, L_ECONNREFUSED = 111,
  L_EHOSTUNREACH = 113, L_EALREADY = 114, L_EINPROGRESS = 115,
};

enum {
  L_O_ACCMODE = 3, L_O_RDONLY = 0, L_O_WRONLY = 1, L_O_RDWR = 2, L_O_CREAT = 0100,
  L_O_EXCL = 0200, L_O_TRUNC = 01000, L_O_APPEND = 02000, L_O_NONBLOCK = 04000,
  L_O_DIRECTORY = 040000, L_O_CLOEXEC = 02000000,
};
enum { L_S_IFREG = 0100000, L_S_IFDIR = 040000, L_S_IFCHR = 020000, L_S_IFIFO = 010000, L_S_IFSOCK = 0140000 };
enum { L_PROT_READ = 1, L_PROT_WRITE = 2, L_PROT_EXEC = 4 };
enum { L_MAP_SHARED = 1, L_MAP_PRIVATE = 2, L_MAP_FIXED = 0x10, L_MAP_ANONYMOUS = 0x20, L_MAP_FIXED_NOREPLACE = 0x100000 };
enum { L_MADV_DONTNEED = 4, L_MADV_FREE = 8, L_MADV_REMOVE = 9 };
enum { L_EPOLLIN = 1, L_EPOLLPRI = 2, L_EPOLLOUT = 4, L_EPOLLERR = 8, L_EPOLLHUP = 0x10, L_EPOLLRDHUP = 0x2000, L_EPOLLONESHOT = 1 << 30 };
#define L_EPOLLET 0x80000000u
enum { L_FUTEX_WAIT = 0, L_FUTEX_WAKE = 1, L_FUTEX_REQUEUE = 3, L_FUTEX_CMP_REQUEUE = 4, L_FUTEX_WAIT_BITSET = 9, L_FUTEX_WAKE_BITSET = 10, L_FUTEX_PRIVATE = 128, L_FUTEX_REALTIME = 256 };

struct l_timespec64 { int64_t tv_sec; int64_t tv_nsec; };
struct l_timespec32 { int32_t tv_sec; int32_t tv_nsec; };
struct l_iovec { void* base; uint32_t size; };
struct l_epoll_event { uint32_t events; uint32_t pad; uint64_t data; };
struct l_pollfd { int fd; short events; short revents; };
struct l_msghdr { void* name; uint32_t namelen; l_iovec* iov; int iovlen; void* control; uint32_t controllen; int flags; };
struct l_stat64 {
  uint64_t st_dev; uint8_t pad0[4]; uint32_t st_ino_; uint32_t st_mode; uint32_t st_nlink;
  uint32_t st_uid; uint32_t st_gid; uint64_t st_rdev; uint8_t pad3[4]; uint32_t pad4;
  int64_t st_size; uint32_t st_blksize; uint32_t pad5; uint64_t st_blocks;
  uint32_t atime_, atime_nsec, mtime_, mtime_nsec, ctime_, ctime_nsec; uint64_t st_ino;
};
struct l_statx_timestamp { int64_t sec; uint32_t nsec; int32_t pad; };
struct l_statx {
  uint32_t mask, blksize; uint64_t attributes; uint32_t nlink, uid, gid; uint16_t mode, pad1; uint64_t ino, size, blocks, attributes_mask;
  l_statx_timestamp atime, btime, ctime, mtime; uint32_t rdev_major, rdev_minor, dev_major, dev_minor; uint64_t mnt_id; uint32_t dio[2]; uint64_t spare[12];
};
struct l_statfs64 { uint32_t type, bsize; uint64_t blocks, bfree, bavail, files, ffree; uint32_t fsid[2], namelen, frsize, flags, spare[4]; } __attribute__((packed, aligned(4)));
struct l_utsname { char sysname[65], nodename[65], release[65], version[65], machine[65], domain[65]; };

enum {
  N_restart_syscall = 0, N_exit = 1, N_read = 3, N_write = 4, N_open = 5, N_close = 6, N_unlink = 10, N_chdir = 12, N_lseek = 19,
  N_getpid = 20, N_access = 33, N_kill = 37, N_rename = 38, N_mkdir = 39, N_rmdir = 40, N_dup = 41, N_pipe = 42, N_brk = 45,
  N_ioctl = 54, N_umask = 60, N_dup2 = 63, N_getppid = 64, N_gettimeofday = 78, N_symlink = 83, N_readlink = 85, N_munmap = 91, N_fchmod = 94, N_setpriority = 97,
  N_fsync = 118, N_uname = 122, N_mprotect = 125, N__llseek = 140, N_getdents = 141, N_flock = 143, N_msync = 144, N_readv = 145, N_writev = 146,
  N_getsid = 147, N_fdatasync = 148, N_mlock = 150, N_sched_setparam = 154, N_sched_setscheduler = 156, N_sched_getscheduler = 157, N_sched_yield = 158, N_nanosleep = 162, N_mremap = 163, N_poll = 168, N_prctl = 172,
  N_rt_sigaction = 174, N_rt_sigprocmask = 175, N_pread64 = 180, N_pwrite64 = 181, N_getcwd = 183, N_sigaltstack = 186, N_ugetrlimit = 191, N_mmap2 = 192,
  N_ftruncate64 = 194, N_stat64 = 195, N_lstat64 = 196, N_fstat64 = 197, N_getuid32 = 199, N_getgid32 = 200, N_geteuid32 = 201, N_getegid32 = 202,
  N_getdents64 = 217, N_madvise = 220, N_fcntl64 = 221, N_gettid = 224, N_futex = 240, N_sched_setaffinity = 241, N_sched_getaffinity = 242, N_exit_group = 248, N_epoll_create = 250, N_epoll_ctl = 251, N_epoll_wait = 252,
  N_set_tid_address = 256, N_clock_gettime = 263, N_clock_getres = 264, N_clock_nanosleep = 265, N_statfs64 = 266, N_fstatfs64 = 267, N_tgkill = 268, N_fadvise = 270,
  N_socket = 281, N_bind = 282, N_connect = 283, N_listen = 284, N_accept = 285, N_getsockname = 286, N_getpeername = 287, N_socketpair = 288, N_send = 289, N_sendto = 290, N_recv = 291, N_recvfrom = 292, N_shutdown = 293, N_setsockopt = 294, N_getsockopt = 295, N_sendmsg = 296, N_recvmsg = 297,
  N_lchown32 = 198, N_fchown32 = 207, N_chown32 = 212, N_inotify_init = 316, N_openat = 322, N_mkdirat = 323, N_fstatat64 = 327, N_unlinkat = 328, N_renameat = 329, N_readlinkat = 332, N_fchmodat = 333, N_faccessat = 334, N_ppoll = 336, N_set_robust_list = 338, N_getcpu = 345, N_epoll_pwait = 346, N_utimensat = 348, N_fallocate = 352,
  N_eventfd2 = 356, N_epoll_create1 = 357, N_dup3 = 358, N_pipe2 = 359, N_inotify_init1 = 360, N_accept4 = 366, N_prlimit64 = 369, N_renameat2 = 382, N_getrandom = 384, N_memfd_create = 385, N_membarrier = 389, N_statx = 397,
  N_clock_gettime64 = 403, N_clock_getres_time64 = 406, N_clock_nanosleep_time64 = 407, N_ppoll_time64 = 414, N_futex_time64 = 422, N_utimensat_time64 = 412, N_faccessat2 = 439,
  N_sysinfo = 116, N_getrusage = 77, N_tkill = 238, N_setitimer = 104, N_ftruncate = 93, N_personality = 136, N_mincore = 219, N_sched_getparam = 155,
};
#endif
