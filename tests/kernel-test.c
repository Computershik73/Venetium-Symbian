#include <poll.h>
/* Files, shared memory and the network of host/kernel, as Chromium uses them.
 * argv[1]: a port on 127.0.0.1 with an HTTP server, or - ; argv[2]: a site. */
#define _GNU_SOURCE
#include "../libc/vs_host.h"
#include <sys/ioctl.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/epoll.h>
#include <sys/eventfd.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <time.h>
#include <unistd.h>
static int bad;
long vs_syscall(long n, long a, long b, long c, long d, long e, long f);
#define CHECK(x) do { if (!(x)) { printf("FAILED line %d: %s (errno %d)\n", __LINE__, #x, errno); bad++; } } while (0)
static int ep, wake;
static void* waker(void* a) { usleep(30000); uint64_t one = 1; write(wake, &one, 8); return 0; }
static double now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1e3 + t.tv_nsec / 1e6; }
static void* receiver(void* fd) { char b[4]; return (void*)(long)recv((int)(long)fd, b, 4, 0); }
int main(int argc, char** argv) {
  char b[4096]; struct stat st;
  mkdir("/tmp/vsk", 0755); CHECK(!stat("/tmp/vsk", &st) && S_ISDIR(st.st_mode)); CHECK(mkdir("/tmp/vsk", 0755) && errno == EEXIST);
  int f = open("/tmp/vsk/a", O_RDWR | O_CREAT | O_TRUNC, 0644); CHECK(f >= 0); CHECK(write(f, "hello world", 11) == 11); CHECK(pwrite(f, "J", 1, 0) == 1);
  CHECK(lseek(f, 0, SEEK_SET) == 0 && read(f, b, 100) == 11 && !memcmp(b, "Jello world", 11)); CHECK(lseek(f, 0, SEEK_END) == 11);
  CHECK(!ftruncate(f, 5000)); CHECK(!fstat(f, &st) && st.st_size == 5000); CHECK(pread(f, b, 10, 4995) == 5 && !b[0]);
  char* m = mmap(0, 5000, PROT_READ, MAP_PRIVATE, f, 0); CHECK(m != MAP_FAILED && !memcmp(m, "Jello", 5) && !m[4999]); CHECK(!munmap(m, 5000)); CHECK(!fsync(f)); close(f);
  CHECK(open("/tmp/vsk/a", O_RDWR | O_CREAT | O_EXCL, 0644) < 0 && errno == EEXIST); CHECK(open("/tmp/vsk/none", O_RDONLY) < 0 && errno == ENOENT);
  f = open("/tmp/vsk/a", O_WRONLY | O_APPEND); CHECK(write(f, "end", 3) == 3); close(f); CHECK(!stat("/tmp/vsk/a", &st) && st.st_size == 5003);
  CHECK(!rename("/tmp/vsk/a", "/tmp/vsk/b")); CHECK(access("/tmp/vsk/a", F_OK) && !access("/tmp/vsk/b", R_OK)); mkdir("/tmp/vsk/sub", 0755);
  DIR* d = opendir("/tmp/vsk"); int files = 0, dirs = 0; for (struct dirent* e; d && (e = readdir(d));) { if (e->d_name[0] == '.') continue; if (e->d_type == DT_DIR) dirs++; else files++; } CHECK(files == 1 && dirs == 1); if (d) closedir(d);
  int dfd = open("/tmp/vsk", O_RDONLY | O_DIRECTORY); CHECK(!fstatat(dfd, "b", &st, 0) && st.st_size == 5003); CHECK(!unlinkat(dfd, "b", 0)); close(dfd); CHECK(!rmdir("/tmp/vsk/sub")); CHECK(!rmdir("/tmp/vsk")); CHECK(stat("/tmp/vsk", &st));
  struct statvfs vf; CHECK(!statvfs("/tmp", &vf) && vf.f_bavail > 0);
  puts("files"); // Shared memory: a memfd, mapped twice.
  {  // An address wished for among the code's: memory of the common kind, which can be given back (PartitionAlloc's wishes are random).
    char* code = mmap(0, 65536, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | VS_MAP_CODE, -1, 0); CHECK(code != MAP_FAILED);
    for (int i = 0; i < 4; i++) {
      size_t size = i == 3 ? 24 << 20 : 2 << 20; char* w = mmap(code + (i << 20), size, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0); CHECK(w != MAP_FAILED); if (w == MAP_FAILED) break;
      CHECK(!mprotect(w + 16384, 16384, PROT_READ | PROT_WRITE)); w[16384] = 1; CHECK(vs_syscall(VS_SYS_decommit, (long)w + 16384, 16384, 0, 0, 0, 0) == 0); CHECK(!mprotect(w + 16384, 16384, PROT_READ | PROT_WRITE)); CHECK(!w[16384]); CHECK(!munmap(w, size)); }
    CHECK(!munmap(code, 65536)); }
  int s = memfd_create("x", MFD_CLOEXEC); CHECK(s >= 0); CHECK(!ftruncate(s, 70000)); char* p = mmap(0, 70000, PROT_READ | PROT_WRITE, MAP_SHARED, s, 0); int s2 = fcntl(s, F_DUPFD_CLOEXEC, 0);
  char* q = mmap(0, 70000, PROT_READ, MAP_SHARED, s2, 0); CHECK(p != MAP_FAILED && q != MAP_FAILED); p[69999] = 42; CHECK(q[69999] == 42); CHECK(!fstat(s2, &st) && st.st_size == 70000); close(s); munmap(p, 70000); CHECK(q[69999] == 42); close(s2); CHECK(!munmap(q, 70000));
  puts("shared memory"); // epoll with a timeout, a wake from another thread, one shot.
  ep = epoll_create1(0); wake = eventfd(0, EFD_NONBLOCK); struct epoll_event e = {EPOLLIN, {.u64 = 77}}, g[8]; CHECK(!epoll_ctl(ep, EPOLL_CTL_ADD, wake, &e));
  double t = now(); CHECK(epoll_wait(ep, g, 8, 25) == 0); t = now() - t; CHECK(t >= 24 && t < 200);
  pthread_t th; pthread_create(&th, 0, waker, 0); t = now(); CHECK(epoll_wait(ep, g, 8, 5000) == 1 && g[0].data.u64 == 77); t = now() - t; CHECK(t < 1000); pthread_join(th, 0); CHECK(epoll_wait(ep, g, 8, 0) == 1); uint64_t n; CHECK(read(wake, &n, 8) == 8);
  e.events = EPOLLIN | EPOLLONESHOT; CHECK(!epoll_ctl(ep, EPOLL_CTL_MOD, wake, &e)); n = 1; write(wake, &n, 8); CHECK(epoll_wait(ep, g, 8, 100) == 1); CHECK(epoll_wait(ep, g, 8, 0) == 0); read(wake, &n, 8);
  int sp[2]; CHECK(!socketpair(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK, 0, sp)); CHECK(recv(sp[0], b, 10, 0) < 0 && errno == EAGAIN); { int there = 7; CHECK(!ioctl(sp[0], FIONREAD, &there) && there == 0); CHECK(send(sp[1], "abc", 3, 0) == 3 && !ioctl(sp[0], FIONREAD, &there) && there == 3 && recv(sp[0], b, 10, 0) == 3); } close(sp[1]); CHECK(recv(sp[0], b, 10, 0) == 0); close(sp[0]);
  {  // shutdown() ends a thread's waiting for the other end (Chromium's sound threads)
    CHECK(!socketpair(AF_UNIX, SOCK_STREAM, 0, sp)); pthread_create(&th, 0, receiver, (void*)(long)sp[0]); usleep(30000); CHECK(!shutdown(sp[0], SHUT_RDWR));
    void* got = (void*)7; pthread_join(th, &got); CHECK(got == 0); CHECK(recv(sp[1], b, 10, 0) == 0); CHECK(send(sp[1], "abc", 3, MSG_NOSIGNAL) < 0 && errno == EPIPE);
    struct pollfd p = {sp[0], POLLIN}; CHECK(poll(&p, 1, 0) == 1 && (p.revents & (POLLIN | POLLHUP)) == (POLLIN | POLLHUP)); close(sp[0]); close(sp[1]);
    CHECK(!socketpair(AF_UNIX, SOCK_STREAM, 0, sp)); CHECK(send(sp[1], "abc", 3, 0) == 3 && !shutdown(sp[1], SHUT_WR)); CHECK(recv(sp[0], b, 10, 0) == 3 && recv(sp[0], b, 10, 0) == 0); CHECK(send(sp[0], "de", 2, 0) == 2 && recv(sp[1], b, 10, 0) == 2); close(sp[0]); close(sp[1]);
  }
  {  // files sent with a message, one lot at a time
    CHECK(!socketpair(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK, 0, sp)); int mem[3]; char* own[3];
    for (int i = 0; i < 3; i++) { mem[i] = memfd_create("x", 0); CHECK(!ftruncate(mem[i], 8192)); own[i] = mmap(0, 8192, PROT_READ | PROT_WRITE, MAP_SHARED, mem[i], 0); CHECK(own[i] != MAP_FAILED); own[i][4097] = 'a' + i; }
    union { struct cmsghdr h; char room[64]; } u; struct iovec v = {"plain", 5}; struct msghdr m = {.msg_iov = &v, .msg_iovlen = 1}; CHECK(sendmsg(sp[0], &m, 0) == 5);
    for (int lot = 0; lot < 2; lot++) { memset(&u, 0, sizeof u); m.msg_control = &u; m.msg_controllen = CMSG_LEN(lot ? 4 : 8); u.h.cmsg_len = CMSG_LEN(lot ? 4 : 8); u.h.cmsg_level = SOL_SOCKET; u.h.cmsg_type = SCM_RIGHTS; memcpy(CMSG_DATA(&u.h), lot ? mem + 2 : mem, lot ? 4 : 8); v.iov_base = lot ? "second" : "first"; v.iov_len = lot ? 6 : 5; CHECK(sendmsg(sp[0], &m, 0) == (int)v.iov_len); }
    for (int i = 0; i < 3; i++) close(mem[i]);
    char got[64]; int at = 0, files = 0; while (at < 16) { v.iov_base = got + at; v.iov_len = sizeof got - at; m.msg_control = &u; m.msg_controllen = sizeof u; int r = recvmsg(sp[1], &m, 0); if (r <= 0) { CHECK(0); break; } at += r;
      struct cmsghdr* c = CMSG_FIRSTHDR(&m); if (!c) continue; int count = (c->cmsg_len - CMSG_LEN(0)) / 4; CHECK(count == (files ? 1 : 2)); CHECK(!(m.msg_flags & MSG_CTRUNC));
      for (int i = 0; i < count; i++) { int fd; memcpy(&fd, CMSG_DATA(c) + i * 4, 4); char* p = mmap(0, 8192, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0); CHECK(p != MAP_FAILED && p[4097] == 'a' + files); if (p != MAP_FAILED) { p[5] = 'z'; CHECK(own[files][5] == 'z'); munmap(p, 8192); } close(fd); files++; } }
    CHECK(files == 3 && at == 16 && !memcmp(got, "plainfirstsecond", 16)); int last = memfd_create("y", 0); memset(&u, 0, sizeof u); m.msg_control = &u; m.msg_controllen = CMSG_LEN(4); u.h.cmsg_len = CMSG_LEN(4); u.h.cmsg_level = SOL_SOCKET; u.h.cmsg_type = SCM_RIGHTS; memcpy(CMSG_DATA(&u.h), &last, 4); v.iov_base = "q"; v.iov_len = 1; CHECK(sendmsg(sp[0], &m, 0) == 1); close(last); close(sp[0]); close(sp[1]); for (int i = 0; i < 3; i++) munmap(own[i], 8192);
  }
  puts("epoll, eventfd, socketpair, files with a message");
  if (argc > 1 && argv[1][0] != '-') {
    struct addrinfo* ai = 0; struct addrinfo h = {.ai_family = AF_INET, .ai_socktype = SOCK_STREAM}; int r = getaddrinfo("localhost", argv[1], &h, &ai); if (r) { printf("getaddrinfo: %d\n", r); bad++; }
    int c = socket(AF_INET, SOCK_STREAM | SOCK_NONBLOCK, 0); CHECK(c >= 0); struct sockaddr_in to = {.sin_family = AF_INET, .sin_port = htons(atoi(argv[1])), .sin_addr = {htonl(0x7f000001)}};
    r = connect(c, (void*)&to, sizeof to); CHECK(!r || errno == EINPROGRESS); e.events = EPOLLOUT; e.data.u64 = 5; CHECK(!epoll_ctl(ep, EPOLL_CTL_ADD, c, &e)); CHECK(epoll_wait(ep, g, 8, 3000) == 1 && g[0].data.u64 == 5 && (g[0].events & EPOLLOUT));
    int err = -1; socklen_t l = 4; CHECK(!getsockopt(c, SOL_SOCKET, SO_ERROR, &err, &l) && !err); const char* rq = "GET /big HTTP/1.0\r\n\r\n"; CHECK(send(c, rq, strlen(rq), 0) == (int)strlen(rq));
    e.events = EPOLLIN; CHECK(!epoll_ctl(ep, EPOLL_CTL_MOD, c, &e)); long sum = 0; int waits = 0; for (;;) { r = recv(c, b, sizeof b, 0); if (r > 0) { sum += r; continue; } if (!r) break; if (errno != EAGAIN) { CHECK(0); break; } waits++; if (epoll_wait(ep, g, 8, 3000) != 1) { CHECK(0); break; } }
    printf("received %ld bytes in %d waits\n", sum, waits); CHECK(sum > 1000000); close(c);
    c = socket(AF_INET, SOCK_STREAM | SOCK_NONBLOCK, 0); to.sin_port = htons(1); r = connect(c, (void*)&to, sizeof to); if (r && errno == EINPROGRESS) { e.events = EPOLLOUT; epoll_ctl(ep, EPOLL_CTL_ADD, c, &e); epoll_wait(ep, g, 8, 3000); l = 4; getsockopt(c, SOL_SOCKET, SO_ERROR, &err, &l); CHECK(err == ECONNREFUSED); } else CHECK(errno == ECONNREFUSED); close(c);
  }
  if (argc > 2) {
    // A site: its name, a connection, a page.
    struct addrinfo* ai = 0; struct addrinfo h = {.ai_family = AF_UNSPEC, .ai_socktype = SOCK_STREAM}; t = now(); int r = getaddrinfo(argv[2], "80", &h, &ai);
    printf("%s: %d in %.0f ms\n", argv[2], r, now() - t); CHECK(!r);
    for (struct addrinfo* a = ai; a; a = a->ai_next) { if (a->ai_family != AF_INET) continue; unsigned char* i = (unsigned char*)&((struct sockaddr_in*)a->ai_addr)->sin_addr; printf("address %d.%d.%d.%d\n", i[0], i[1], i[2], i[3]);
      int c = socket(AF_INET, SOCK_STREAM | SOCK_NONBLOCK, 0); CHECK(c >= 0); t = now(); r = connect(c, a->ai_addr, a->ai_addrlen); CHECK(!r || errno == EINPROGRESS); e.events = EPOLLOUT; e.data.u64 = 9; CHECK(!epoll_ctl(ep, EPOLL_CTL_ADD, c, &e)); CHECK(epoll_wait(ep, g, 8, 20000) == 1);
      int err = -1; socklen_t l = 4; getsockopt(c, SOL_SOCKET, SO_ERROR, &err, &l); printf("connected: error %d in %.0f ms\n", err, now() - t); CHECK(!err);
      char rq[300]; snprintf(rq, 300, "GET / HTTP/1.0\r\nHost: %s\r\n\r\n", argv[2]); CHECK(send(c, rq, strlen(rq), 0) == (int)strlen(rq)); e.events = EPOLLIN; epoll_ctl(ep, EPOLL_CTL_MOD, c, &e); long sum = 0; int first = 1; t = now();
      for (;;) { r = recv(c, b, sizeof b, 0); if (r > 0) { if (first) { first = 0; printf("%.*s\n", (int)strcspn(b, "\r\n"), b); } sum += r; continue; } if (!r) break; if (errno != EAGAIN) { CHECK(0); break; } if (epoll_wait(ep, g, 8, 20000) != 1) { CHECK(0); break; } }
      printf("%ld bytes in %.0f ms\n", sum, now() - t); CHECK(sum > 100); close(c); break; }
  }
  puts("memory given back, fonts, code");
  { /* zeros after MADV_DONTNEED, and usable at once; one page and many */
    unsigned char* p = mmap(0, 64 * 4096, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0); CHECK(p != MAP_FAILED); memset(p, 7, 64 * 4096);
    CHECK(!madvise(p + 4096, 4096, MADV_DONTNEED)); CHECK(!madvise(p + 8 * 4096, 32 * 4096, MADV_DONTNEED)); int sum = 0; for (int i = 0; i < 64 * 4096; i++) sum += p[i]; CHECK(sum == 7 * 31 * 4096);
    memset(p, 1, 64 * 4096); CHECK(p[4096] == 1 && p[20 * 4096] == 1); CHECK(!munmap(p, 64 * 4096)); }
  { /* the same font's file twice: each unmapped by itself */
    mkdir("/tmp/vsk", 0755); int w = open("/tmp/vsk/a.ttf", O_WRONLY | O_CREAT | O_TRUNC, 0644); memset(b, 5, 4096); for (int i = 0; i < 20; i++) write(w, b, 4096); close(w);
    int f1 = open("/tmp/vsk/a.ttf", O_RDONLY), f2 = open("/tmp/vsk/a.ttf", O_RDONLY); char *one = mmap(0, 81920, PROT_READ, MAP_PRIVATE, f1, 0), *two = mmap(0, 81920, PROT_READ, MAP_PRIVATE, f2, 0); close(f1); close(f2);
    CHECK(one != MAP_FAILED && two != MAP_FAILED && one[81919] == 5 && two[0] == 5); CHECK(!munmap(one, 81920)); CHECK(two[81919] == 5 && two[4096] == 5); CHECK(!munmap(two, 81920));
    f1 = open("/tmp/vsk/a.ttf", O_RDONLY); one = mmap(0, 81920, PROT_READ, MAP_PRIVATE, f1, 0); close(f1); CHECK(one != MAP_FAILED && one[70000] == 5); CHECK(!munmap(one, 81920)); unlink("/tmp/vsk/a.ttf"); rmdir("/tmp/vsk"); }
  for (int i = 0; i < 3; i++) { /* room for code that is given back, below code that stays, and taken again */
    unsigned char *low = mmap(0, 256 * 1024, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0), *high = mmap(0, 2 << 20, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0); CHECK(low != MAP_FAILED && high != MAP_FAILED);
    memset(low, 0xaa, 256 * 1024); memset(high, 0xbb, 2 << 20); CHECK(!munmap(high, 2 << 20)); CHECK(low[256 * 1024 - 1] == 0xaa); high = mmap(0, 2 << 20, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0); CHECK(high != MAP_FAILED);
    static const unsigned kReturn42[] = {0xe3a0002a, 0xe12fff1e}; memcpy(high + (2 << 20) - 4096, kReturn42, 8); vs_syscall(VS_SYS_cacheflush, (long)high + (2 << 20) - 4096, 4096, 0, 0, 0, 0); CHECK(((int (*)(void))(high + (2 << 20) - 4096))() == 42);
    CHECK(!munmap(high, 2 << 20)); CHECK(low[0] == 0xaa); CHECK(!munmap(low, 256 * 1024)); }
  puts(bad ? "FAILED" : "all right"); return bad != 0;
}
