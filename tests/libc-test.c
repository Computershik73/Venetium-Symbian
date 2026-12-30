/* What the engine needs of musl and of whoever loads it. */
#define _GNU_SOURCE
#include <errno.h>
#include <math.h>
#include <poll.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/epoll.h>
#include <sys/eventfd.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>
static __thread int tl = 41; static __thread char big[3000]; static __thread _Alignas(16) int al = 7;
static atomic_int n; static _Atomic uint64_t wide; static pthread_mutex_t m = PTHREAD_MUTEX_INITIALIZER; static pthread_cond_t c = PTHREAD_COND_INITIALIZER;
static int turn, bad; static pthread_key_t key; static atomic_int destroyed;
#define CHECK(x) do { if (!(x)) { printf("FAILED line %d: %s (errno %d)\n", __LINE__, #x, errno); bad++; } } while (0)
static void gone(void* p) { destroyed++; }
static void* f(void* a) {
  long id = (long)a; CHECK(tl == 41 && al == 7 && ((uintptr_t)&al & 15) == 0); tl = id; big[2999] = id; pthread_setspecific(key, a);
  pthread_attr_t at; void* s; size_t z; CHECK(!pthread_getattr_np(pthread_self(), &at)); pthread_attr_getstack(&at, &s, &z);
  CHECK((char*)&id > (char*)s && (char*)&id < (char*)s + z); pthread_attr_destroy(&at);
  for (int i = 0; i < 20000; i++) { n++; wide += 0x100000001ull; }
  for (int r = 0; r < 20; r++) { pthread_mutex_lock(&m); while (turn % 8 != id - 1) pthread_cond_wait(&c, &m); turn++; pthread_cond_broadcast(&c); pthread_mutex_unlock(&m); }
  CHECK(tl == id && big[2999] == (char)id); return (void*)(id * 2);
}
static void* d(void* a) { atomic_fetch_add((atomic_int*)a, 1); return 0; }
__attribute__((constructor)) static void ctor(void) { tl = 41; n = 0; }
int main(int argc, char** argv) {
  printf("argc %d, %s, page %ld\n", argc, argv[0], sysconf(_SC_PAGESIZE)); pthread_key_create(&key, gone);
  pthread_t t[8]; void* r;
  for (long i = 0; i < 8; i++) CHECK(!pthread_create(&t[i], 0, f, (void*)(i + 1)));
  for (long i = 0; i < 8; i++) { CHECK(!pthread_join(t[i], &r)); CHECK((long)r == (i + 1) * 2); }
  puts("threads"); CHECK(n == 160000); CHECK(wide == 160000 * 0x100000001ull); CHECK(destroyed == 8);
  static atomic_int det; pthread_attr_t at; pthread_attr_init(&at); pthread_attr_setdetachstate(&at, PTHREAD_CREATE_DETACHED);
  for (int i = 0; i < 100; i++) CHECK(!pthread_create(&t[0], &at, d, &det)); for (int i = 0; det < 100 && i < 500; i++) usleep(2000); CHECK(det == 100);
  struct timespec a, b; clock_gettime(CLOCK_MONOTONIC, &a); pthread_mutex_lock(&m); clock_gettime(CLOCK_REALTIME, &b); b.tv_nsec += 30000000; if (b.tv_nsec >= 1000000000) b.tv_sec++, b.tv_nsec -= 1000000000;
  CHECK(pthread_cond_timedwait(&c, &m, &b) == ETIMEDOUT); clock_gettime(CLOCK_MONOTONIC, &b); double ms = (b.tv_sec - a.tv_sec) * 1e3 + (b.tv_nsec - a.tv_nsec) / 1e6; CHECK(ms >= 29 && ms < 500);
  puts("time"); char* p = mmap(0, 8 << 20, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0); CHECK(p != MAP_FAILED);
  CHECK(!mprotect(p + (2 << 20), 65536, PROT_READ | PROT_WRITE)); memset(p + (2 << 20), 5, 65536); CHECK(!madvise(p + (2 << 20), 65536, MADV_DONTNEED)); CHECK(p[2 << 20] == 0); CHECK(!munmap(p, 8 << 20));
  puts("memory"); uint32_t* x = mmap(0, 4096, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_ANONYMOUS | 0x10000000, -1, 0); CHECK(x != MAP_FAILED); x[0] = 0xe3a0002a; x[1] = 0xe12fff1e; extern long vs_syscall(long, long, long, long, long, long, long); vs_syscall(0x5605, (long)x, 8, 0, 0, 0, 0); CHECK(((int (*)(void))x)() == 42);
  puts("generated code"); int ep = epoll_create1(0), ev = eventfd(0, EFD_NONBLOCK); struct epoll_event e = {EPOLLIN, {.fd = ev}}; CHECK(ep >= 0 && ev >= 0); CHECK(!epoll_ctl(ep, EPOLL_CTL_ADD, ev, &e)); CHECK(epoll_wait(ep, &e, 1, 5) == 0);
  uint64_t one = 1; CHECK(write(ev, &one, 8) == 8); CHECK(epoll_wait(ep, &e, 1, 1000) == 1); CHECK(read(ev, &one, 8) == 8 && one == 1); CHECK(epoll_wait(ep, &e, 1, 0) == 0);
  int pp[2]; CHECK(!pipe(pp)); CHECK(write(pp[1], "hi", 2) == 2); struct pollfd pf = {pp[0], POLLIN, 0}; CHECK(poll(&pf, 1, 100) == 1); char q[4]; CHECK(read(pp[0], q, 4) == 2);
  puts("epoll, pipes"); static const long long v[] = {0, 1, -1, 2, 3, -7, 10, 1000, 65535, 65536, 1234567891, -1234567891, 2147483647, -2147483647 - 1, 4294967296ll, 123456789012345ll, -987654321098765432ll};
  for (int i = 0; i < 17; i++) for (int k = 1; k < 17; k++) { volatile int x4 = v[i], y4 = v[k]; volatile unsigned xu = x4, yu = y4; volatile long long x8 = v[i], y8 = v[k]; volatile unsigned long long xv = x8, yv = y8;
    if (y4 && !(x4 == -2147483647 - 1 && y4 == -1)) { int q4 = x4 / y4, r4 = x4 % y4; CHECK(q4 * y4 + r4 == x4 && (r4 < 0 ? -(long long)r4 : r4) < (y4 < 0 ? -(long long)y4 : y4) && (!r4 || (r4 < 0) == (x4 < 0))); }
    if (yu) { unsigned q4 = xu / yu, r4 = xu % yu; CHECK(q4 * yu + r4 == xu && r4 < yu); } long long q8 = x8 / y8, r8 = x8 % y8; CHECK(q8 * y8 + r8 == x8 && (!r8 || (r8 < 0) == (x8 < 0))); CHECK(xv / yv * yv + xv % yv == xv && xv % yv < yv); }
  puts("division"); volatile double z = 2.0; char s[64]; snprintf(s, 64, "%.12f %.3f %lld", sqrt(z), sin(z), 123456789012345ll / (long long)z); CHECK(!strcmp(s, "1.414213562373 0.909 61728394506172"));
  FILE* o = fopen("/tmp/vs-libc-test", "w"); CHECK(o); if (!o) return 1; fprintf(o, "one\ntwo\n"); fclose(o); o = fopen("/tmp/vs-libc-test", "r"); CHECK(o && fgets(s, 64, o) && !strcmp(s, "one\n")); fclose(o); unlink("/tmp/vs-libc-test");
  puts(bad ? "FAILED" : "all right"); return bad != 0;
}
