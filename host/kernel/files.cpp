// Copyright 2026 The Venetium-symbian Authors. GPL-3.0 (see LICENSE).
//
// File descriptors: files and directories of the port's, sockets of the
// port's, and what is made here: pipes, eventfd, epoll, memfd, and the few
// names in /dev and /proc that Chromium reads.

#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include "linux_abi.h"
#include "vsk.h"

namespace {

enum Kind { kFree, kFile, kDirectory, kText, kNull, kRandom, kLog, kPipe, kEvent, kEpoll, kSocket, kMemory };

struct File;

struct Watch {  // of a file by an epoll
  File* file;
  File* epoll;
  uint32_t events;
  uint64_t data;
  bool changed;   // since it was last told (EPOLLET)
  bool disabled;  // EPOLLONESHOT, told already
  Watch* next_of_file;
  Watch* next_of_epoll;
  int fd;
};

// Files sent along with a message (SCM_RIGHTS): they come with the byte `at` of
// the stream. That is how Chromium's parts hand each other their shared memory.
struct Handles {
  Handles* next;
  vsk_u64 at;
  int count;
  File* files[1];
};

const unsigned kPipeSize = 16384;
struct Pipe {
  char data[kPipeSize];
  unsigned from, count;
  vsk_u64 read;  // all bytes so far; read + count: all written
  Handles* handles;
  int readers, writers;
  bool over;  // shutdown(): what is in it can be read, more does not come
  File* reader;
  File* writer;
};

struct File {
  Kind kind;
  int references;
  int flags;  // O_...
  intptr_t handle;
  vsk_i64 position;
  union {
    struct { char* text; unsigned size; } text;
    struct { Pipe* in; Pipe* out; bool pair; } pipe;
    struct { vsk_u64 count; bool semaphore; } event;
    struct { Watch* watches; VskThread* waiting; int cursor; } epoll;
    struct { uint32_t ready; bool stream; } socket;
    VskShared* shared;
  };
  Watch* watches;
  char path[1];
};

const int kMostFiles = 1024;
VskLock g_lock;  // the table, readiness, who waits
File* g_files[kMostFiles];
VskThread* g_pollers;
char g_directory[256] = "/";
int g_umask = 022;

void* Alloc(size_t size) {
  void* p = vsk_alloc(size);
  if (p) memset(p, 0, size);
  return p;
}
void Free(void* p) {
  if (p) vsk_free(p);
}

File* NewFile(Kind kind, int flags, const char* path = "") {
  size_t n = strlen(path);
  File* f = (File*)Alloc(sizeof(File) + n);
  if (!f) return NULL;
  f->kind = kind; f->references = 1; f->flags = flags; memcpy(f->path, path, n + 1);
  return f;
}

File* Get(int fd) {  // with a reference of the caller's
  VskGuard guard(&g_lock);
  if (fd < 0 || fd >= kMostFiles || !g_files[fd]) return NULL;
  g_files[fd]->references++;
  return g_files[fd];
}

// ---- readiness (all with g_lock held) --------------------------------------------

uint32_t Ready(File* f) {
  switch (f->kind) {
    case kPipe: {
      uint32_t r = 0;
      if (f->pipe.in && f->pipe.in->over) r |= L_EPOLLIN | L_EPOLLRDHUP | (f->pipe.out && f->pipe.out->over ? L_EPOLLHUP : 0);
      if (f->pipe.in) { if (f->pipe.in->count) r |= L_EPOLLIN; if (!f->pipe.in->writers) r |= f->pipe.pair ? L_EPOLLIN | L_EPOLLHUP | L_EPOLLRDHUP : L_EPOLLHUP; }
      if (f->pipe.out) { if (f->pipe.out->count < kPipeSize) r |= L_EPOLLOUT; if (!f->pipe.out->readers) r |= L_EPOLLERR; }
      return r;
    }
    case kEvent: return (f->event.count ? L_EPOLLIN : 0) | (f->event.count < 0xfffffffffffffffeull ? L_EPOLLOUT : 0);
    case kSocket: return f->socket.ready;
    case kEpoll:
      for (Watch* w = f->epoll.watches; w; w = w->next_of_epoll)
        if (!w->disabled && (Ready(w->file) & (w->events | L_EPOLLERR | L_EPOLLHUP))) return L_EPOLLIN;
      return 0;
    default: return L_EPOLLIN | L_EPOLLOUT;
  }
}

void Changed(File* f) {
  for (Watch* w = f->watches; w; w = w->next_of_file) {
    w->changed = true;
    for (VskThread* t = w->epoll->epoll.waiting; t; t = t->next)
      if (!t->queued) { t->queued = 1; vsk_port_sem_post(&t->sem); }
    if (w->epoll->watches) Changed(w->epoll);
  }
  for (VskThread* t = g_pollers; t; t = t->next)
    if (!t->queued) { t->queued = 1; vsk_port_sem_post(&t->sem); }
}

void Enter(VskThread** list, VskThread* self) { self->queued = 0; self->next = *list; *list = self; }
void Leave(VskThread** list, VskThread* self) {
  for (VskThread** p = list; *p; p = &(*p)->next) if (*p == self) { *p = self->next; break; }
}

// Waits until something Changed() or `deadline` (monotonic, < 0: none). g_lock is
// held at the call and after it. 0 when the time is over.
int WaitIn(VskThread** list, vsk_i64 deadline) {
  VskThread* self = vsk_self();
  Enter(list, self);
  vsk_port_unlock(&g_lock);
  vsk_i64 us = -1;
  if (deadline >= 0) { us = (deadline - vsk_port_monotonic_ns() + 999) / 1000; if (us < 0) us = 0; }
  int woken = us == 0 ? 0 : vsk_port_sem_wait(&self->sem, us);
  vsk_port_lock(&g_lock);
  Leave(list, self);
  if (!woken && self->queued) vsk_port_sem_wait(&self->sem, -1);  // posted meanwhile
  return woken || self->queued;
}

void WatchSocket(File* f, uint32_t events) {
  uint32_t missing = events & (L_EPOLLIN | L_EPOLLOUT) & ~f->socket.ready;
  if (missing) vsk_port_socket_watch(f->handle, missing);
}

// ---- the end of a file ----------------------------------------------------------------

void RemoveWatch(Watch* w) {
  for (Watch** p = &w->file->watches; *p; p = &(*p)->next_of_file) if (*p == w) { *p = w->next_of_file; break; }
  for (Watch** p = &w->epoll->epoll.watches; *p; p = &(*p)->next_of_epoll) if (*p == w) { *p = w->next_of_epoll; break; }
  Free(w);
}

void Put(File* f);
void DropHandles(Handles* h) {  // (without g_lock)
  while (h) {
    Handles* next = h->next;
    for (int i = 0; i < h->count; i++) if (h->files[i]) Put(h->files[i]);
    Free(h);
    h = next;
  }
}

void Put(File* f) {
  Handles* dropped = NULL;
  {
    VskGuard guard(&g_lock);
    if (--f->references) return;
    while (f->watches) RemoveWatch(f->watches);
    if (f->kind == kEpoll) while (f->epoll.watches) RemoveWatch(f->epoll.watches);
    if (f->kind == kPipe) {
      Pipe* in = f->pipe.in; Pipe* out = f->pipe.out;
      if (in) { in->readers--; in->reader = NULL; if (!in->readers) { dropped = in->handles; in->handles = NULL; } if (in->writer) Changed(in->writer); if (!in->readers && !in->writers) Free(in); }
      if (out) { out->writers--; out->writer = NULL; if (out->reader) Changed(out->reader); if (!out->readers && !out->writers) Free(out); }
    }
  }
  DropHandles(dropped);
  if (f->kind == kFile || f->kind == kDirectory) vsk_port_close(f->handle);
  if (f->kind == kSocket) vsk_port_socket_close(f->handle);
  if (f->kind == kText) Free(f->text.text);
  if (f->kind == kMemory) vsk_shared_drop(f->shared);
  Free(f);
}

int Install(File* f, int from = 0) {
  if (!f) return -L_ENOMEM;
  {
    VskGuard guard(&g_lock);
    for (int i = from; i < kMostFiles; i++) if (!g_files[i]) { g_files[i] = f; return i; }
  }
  Put(f);
  return -L_EMFILE;
}

int Close(int fd) {
  File* f;
  {
    VskGuard guard(&g_lock);
    if (fd < 0 || fd >= kMostFiles || !g_files[fd]) return -L_EBADF;
    f = g_files[fd];
    g_files[fd] = NULL;
    // (Whatever watched this number does not any more, others' references or not.)
    for (Watch* w = f->watches; w;) { Watch* next = w->next_of_file; if (w->fd == fd) RemoveWatch(w); w = next; }
  }
  Put(f);
  return 0;
}

// ---- reading and writing -----------------------------------------------------------------

// `take`: gets the files that come with what was read (the caller's then).
int PipeRead(File* f, char* to, size_t size, bool peek, bool wait, Handles** take) {
  Pipe* p = f->pipe.in;
  if (!p) return -L_EBADF;
  VskGuard guard(&g_lock);
  while (!p->count) {
    if (!p->writers || p->over) return 0;
    if ((f->flags & L_O_NONBLOCK) || !wait) return -L_EAGAIN;
    WaitIn(&g_pollers, -1);
  }
  unsigned n = p->count < size ? p->count : (unsigned)size, first = kPipeSize - p->from;
  // (One lot of files at a time: the next lot's bytes stay for the next call.)
  Handles* h = p->handles;
  if (h && h->next && h->next->at - p->read < n) n = (unsigned)(h->next->at - p->read);
  if (first > n) first = n;
  memcpy(to, p->data + p->from, first); memcpy(to + first, p->data, n - first);
  if (!peek) {
    if (h && h->at - p->read < n) { p->handles = h->next; h->next = NULL; *take = h; }
    p->from = (p->from + n) % kPipeSize; p->count -= n; p->read += n;
    if (p->writer) Changed(p->writer);
  }
  return n;
}

int PipeRead(File* f, char* to, size_t size, bool peek, bool wait) {
  Handles* h = NULL;
  int r = PipeRead(f, to, size, peek, wait, &h);
  DropHandles(h);
  return r;
}

// Whoever waits for it at either end wakes up (so Chromium ends its sound threads).
int PipeShutdown(File* f, int how) {
  if (how < 0 || how > 2) return -L_EINVAL;
  VskGuard guard(&g_lock);
  if (how != 1 && f->pipe.in) f->pipe.in->over = true;
  if (how != 0 && f->pipe.out) f->pipe.out->over = true;
  File* other = f->pipe.in ? f->pipe.in->writer : f->pipe.out ? f->pipe.out->reader : NULL;
  Changed(f);
  if (other) Changed(other);
  return 0;
}

// `give`: files to go with the first byte; NULL again once they are under way.
int PipeWrite(File* f, const char* from, size_t size, bool wait, Handles** give = NULL) {
  Pipe* p = f->pipe.out;
  if (!p) return -L_EBADF;
  VskGuard guard(&g_lock);
  size_t done = 0;
  while (done < size) {
    if (!p->readers || p->over) return done ? (int)done : -L_EPIPE;
    unsigned room = kPipeSize - p->count;
    // (Short messages are not cut.)
    if (!room || (size <= 4096 && room < size)) {
      if ((f->flags & L_O_NONBLOCK) || !wait) return done ? (int)done : -L_EAGAIN;
      WaitIn(&g_pollers, -1);
      continue;
    }
    unsigned n = size - done < room ? (unsigned)(size - done) : room, at = (p->from + p->count) % kPipeSize, first = kPipeSize - at;
    if (first > n) first = n;
    if (give && *give) {
      (*give)->at = p->read + p->count;
      Handles** last = &p->handles;
      while (*last) last = &(*last)->next;
      *last = *give; *give = NULL;
    }
    memcpy(p->data + at, from + done, first); memcpy(p->data, from + done + first, n - first);
    p->count += n; done += n;
    if (p->reader) Changed(p->reader);
  }
  return (int)done;
}

int SocketIO(File* f, bool out, void* data, size_t size, int flags, void* address, unsigned* address_size, unsigned to_size) {
  uint32_t bit = out ? L_EPOLLOUT : L_EPOLLIN;
  bool wait = !(f->flags & L_O_NONBLOCK) && !(flags & 0x40);  // MSG_DONTWAIT
  for (;;) {
    { VskGuard guard(&g_lock); f->socket.ready &= ~bit; }
    int r = out ? vsk_port_send(f->handle, data, size, flags, address, to_size) : vsk_port_recv(f->handle, data, size, flags, address, address_size);
    VskGuard guard(&g_lock);
    if (r != -L_EAGAIN) { f->socket.ready |= bit; return r; }
    WatchSocket(f, bit);
    if (!wait) return r;
    while (!(f->socket.ready & (bit | L_EPOLLERR | L_EPOLLHUP))) WaitIn(&g_pollers, -1);
  }
}

int ReadAt(File* f, void* to, size_t size, vsk_i64 at) {
  switch (f->kind) {
    case kFile: return vsk_port_pread(f->handle, to, size, at);
    case kText: {
      if (at >= f->text.size) return 0;
      size_t n = f->text.size - (size_t)at < size ? f->text.size - (size_t)at : size;
      memcpy(to, f->text.text + at, n);
      return (int)n;
    }
    case kMemory: {
      if (at >= (vsk_i64)f->shared->size) return 0;
      size_t n = f->shared->size - (size_t)at < size ? f->shared->size - (size_t)at : size;
      memcpy(to, (char*)f->shared->at + at, n);
      return (int)n;
    }
    case kDirectory: return -L_EISDIR;
    default: return -L_ESPIPE;
  }
}

int WriteAt(File* f, const void* from, size_t size, vsk_i64 at) {
  if ((f->flags & L_O_ACCMODE) == L_O_RDONLY) return -L_EBADF;
  if (f->kind == kFile) return vsk_port_pwrite(f->handle, from, size, at);
  if (f->kind == kMemory) {
    if (at + (vsk_i64)size > (vsk_i64)f->shared->size) return -L_ENOSPC;
    memcpy((char*)f->shared->at + at, from, size);
    return (int)size;
  }
  return -L_ESPIPE;
}

int Read(File* f, void* to, size_t size) {
  switch (f->kind) {
    case kNull: return 0;
    case kRandom: vsk_port_random(to, size); return (int)size;
    case kPipe: return PipeRead(f, (char*)to, size, false, true);
    case kSocket: return SocketIO(f, false, to, size, 0, NULL, NULL, 0);
    case kEvent: {
      if (size < 8) return -L_EINVAL;
      VskGuard guard(&g_lock);
      while (!f->event.count) {
        if (f->flags & L_O_NONBLOCK) return -L_EAGAIN;
        WaitIn(&g_pollers, -1);
      }
      vsk_u64 n = f->event.semaphore ? 1 : f->event.count;
      f->event.count -= n;
      memcpy(to, &n, 8);
      return 8;
    }
    case kLog: return 0;
    case kEpoll: return -L_EINVAL;
    default: {
      int r = ReadAt(f, to, size, f->position);
      if (r > 0) f->position += r;
      return r;
    }
  }
}

int Write(File* f, const void* from, size_t size) {
  switch (f->kind) {
    case kNull: case kRandom: return (int)size;
    case kLog: vsk_port_log((const char*)from, size); return (int)size;
    case kPipe: return PipeWrite(f, (const char*)from, size, true);
    case kSocket: return SocketIO(f, true, (void*)from, size, 0, NULL, NULL, 0);
    case kEvent: {
      if (size < 8) return -L_EINVAL;
      vsk_u64 n;
      memcpy(&n, from, 8);
      VskGuard guard(&g_lock);
      f->event.count += n;
      Changed(f);
      return 8;
    }
    case kText: case kEpoll: case kDirectory: return -L_EBADF;
    default: {
      if (f->flags & L_O_APPEND) { VskStat st; if (f->kind == kFile && !vsk_port_fstat(f->handle, &st)) f->position = st.size; }
      int r = WriteAt(f, from, size, f->position);
      if (r > 0) f->position += r;
      return r;
    }
  }
}

long Vector(int fd, const l_iovec* v, int count, bool out) {
  File* f = Get(fd);
  if (!f) return -L_EBADF;
  long sum = 0;
  for (int i = 0; i < count; i++) {
    if (!v[i].size) continue;
    int r = out ? Write(f, v[i].base, v[i].size) : Read(f, v[i].base, v[i].size);
    if (r < 0) { if (!sum) sum = r; break; }
    sum += r;
    if ((unsigned)r < v[i].size) break;
  }
  Put(f);
  return sum;
}

// ---- names --------------------------------------------------------------------------------

int FullPath(int at, const char* path, char* to, size_t room) {
  char base[300];
  base[0] = 0;
  if (path[0] != '/') {
    if (at == -100) {
      VskGuard guard(&g_lock);
      strcpy(base, g_directory);
    } else {
      File* f = Get(at);
      if (!f) return -L_EBADF;
      if (strlen(f->path) >= sizeof base) { Put(f); return -L_ENAMETOOLONG; }
      strcpy(base, f->path);
      Put(f);
    }
  }
  if (strlen(base) + strlen(path) + 2 > room) return -L_ENAMETOOLONG;
  size_t n = 0;
  to[0] = '/'; to[1] = 0;
  for (int part = 0; part < 2; part++) {
    const char* p = part ? path : base;
    while (*p) {
      while (*p == '/') p++;
      const char* e = p;
      while (*e && *e != '/') e++;
      size_t k = e - p;
      if (k == 0 || (k == 1 && p[0] == '.')) {
      } else if (k == 2 && p[0] == '.' && p[1] == '.') {
        while (n && to[n] != '/') n--;
        to[n] = 0;
      } else {
        to[n++] = '/'; memcpy(to + n, p, k); n += k; to[n] = 0;
      }
      p = e;
    }
  }
  if (!n) { to[0] = '/'; to[1] = 0; }
  return 0;
}

File* NewText(const char* format, ...) {
  char text[1024];
  va_list list;
  va_start(list, format);
  int n = vsnprintf(text, sizeof text, format, list);
  va_end(list);
  File* f = NewFile(kText, L_O_RDONLY);
  if (!f) return NULL;
  f->text.text = (char*)Alloc(n + 1);
  if (!f->text.text) { Put(f); return NULL; }
  memcpy(f->text.text, text, n + 1);
  f->text.size = n;
  return f;
}

bool Special(const char* path) { return !strncmp(path, "/dev/", 5) || !strncmp(path, "/proc/", 6) || !strncmp(path, "/sys/", 5); }

int OpenSpecial(const char* path, int flags) {
  if (!strcmp(path, "/dev/null")) return Install(NewFile(kNull, flags));
  if (!strcmp(path, "/dev/urandom") || !strcmp(path, "/dev/random")) return Install(NewFile(kRandom, flags));
  if (!strcmp(path, "/proc/meminfo")) {
    VsMemory m;
    vsk_port_memory_info(&m);
    unsigned total = m.total >> 10, free = m.free >> 10;
    return Install(NewText("MemTotal: %u kB\nMemFree: %u kB\nMemAvailable: %u kB\nBuffers: 0 kB\nCached: 0 kB\nActive(anon): 0 kB\nInactive(anon): 0 kB\nActive(file): 0 kB\nInactive(file): 0 kB\nSwapTotal: 0 kB\nSwapFree: 0 kB\nDirty: 0 kB\nSReclaimable: 0 kB\n", total, free, free));
  }
  if (!strcmp(path, "/proc/self/statm")) {
    VsMemory m;
    memset(&m, 0, sizeof m);
    vsk_memory_count(&m);
    unsigned v = m.reserved / 4096, r = m.mapped / 4096;
    return Install(NewText("%u %u 0 0 0 %u 0\n", v, r, r));
  }
  if (!strcmp(path, "/proc/cpuinfo"))
    return Install(NewText("processor\t: 0\nmodel name\t: ARMv6-compatible processor rev 4 (v6l)\nFeatures\t: half thumb fastmult vfp edsp java tls\nCPU implementer\t: 0x41\nCPU architecture: 7\nCPU variant\t: 0x0\nCPU part\t: 0xb76\nCPU revision\t: 4\n\nHardware\t: Symbian\n"));
  return -L_ENOENT;
}

int Open(int at, const char* path, int flags) {
  char full[512];
  int r = FullPath(at, path, full, sizeof full);
  if (r < 0) return r;
  if (Special(full)) return OpenSpecial(full, flags);
  intptr_t handle = 0;
  int directory = 0;
  r = vsk_port_open(full, flags, &handle, &directory);
  if (r < 0) return r;
  File* f = NewFile(directory ? kDirectory : kFile, flags, full);
  if (!f) { vsk_port_close(handle); return -L_ENOMEM; }
  f->handle = handle;
  return Install(f);
}

unsigned Hash(const char* s) { unsigned h = 2166136261u; for (; *s; s++) h = (h ^ (unsigned char)(*s | 32)) * 16777619u; return h ? h : 1; }

void FillStat(const VskStat& s, Kind kind, unsigned ino, l_stat64* st) {
  memset(st, 0, sizeof *st);
  unsigned mode = s.directory ? L_S_IFDIR | 0755 : kind == kSocket ? L_S_IFSOCK | 0600 : kind == kPipe ? L_S_IFIFO | 0600 : kind == kNull || kind == kRandom || kind == kLog ? L_S_IFCHR | 0600 : L_S_IFREG | (s.read_only ? 0444 : 0644);
  st->st_dev = 1; st->st_ino = st->st_ino_ = ino; st->st_mode = mode; st->st_nlink = 1; st->st_size = s.size; st->st_blksize = 4096; st->st_blocks = (s.size + 511) / 512;
  st->atime_ = st->mtime_ = st->ctime_ = (uint32_t)(s.mtime_ns / 1000000000); st->atime_nsec = st->mtime_nsec = st->ctime_nsec = (uint32_t)(s.mtime_ns % 1000000000);
}

int StatFile(File* f, l_stat64* st) {
  VskStat s;
  memset(&s, 0, sizeof s);
  int r = 0;
  if (f->kind == kFile) r = vsk_port_fstat(f->handle, &s);
  if (f->kind == kDirectory) s.directory = 1;
  if (f->kind == kText) s.size = f->text.size;
  if (f->kind == kMemory) s.size = f->shared->size;
  if (r < 0) return r;
  // (Shared memory is known by its number, also when its last descriptor is
  // gone and only mappings are left: its place is its own for that long.)
  FillStat(s, f->kind, f->path[0] ? Hash(f->path) : (unsigned)(f->kind == kMemory && f->shared->at ? f->shared->at : (uintptr_t)f), st);
  return 0;
}

int StatPath(int at, const char* path, l_stat64* st, int flags) {
  if (!path[0] && (flags & 0x1000)) {  // AT_EMPTY_PATH
    File* f = Get(at);
    if (!f) return -L_EBADF;
    int r = StatFile(f, st);
    Put(f);
    return r;
  }
  char full[512];
  int r = FullPath(at, path, full, sizeof full);
  if (r < 0) return r;
  if (Special(full)) {
    int fd = OpenSpecial(full, 0);
    if (fd < 0) return fd;
    File* f = Get(fd);
    r = StatFile(f, st);
    Put(f);
    Close(fd);
    return r;
  }
  VskStat s;
  memset(&s, 0, sizeof s);
  r = vsk_port_stat(full, &s);
  if (r < 0) return r;
  FillStat(s, kFile, Hash(full), st);
  return 0;
}

long Statx(int at, const char* path, int flags, l_statx* x) {
  l_stat64 st;
  int r = StatPath(at, path, &st, flags);
  if (r < 0) return r;
  memset(x, 0, sizeof *x);
  x->mask = 0x7ff | 0x800; x->blksize = 4096; x->nlink = 1; x->mode = (uint16_t)st.st_mode; x->ino = st.st_ino; x->size = st.st_size; x->blocks = st.st_blocks; x->dev_minor = 1;
  x->atime.sec = x->btime.sec = x->ctime.sec = x->mtime.sec = st.mtime_; x->atime.nsec = x->btime.nsec = x->ctime.nsec = x->mtime.nsec = st.mtime_nsec;
  return 0;
}

long ReadDirectory(int fd, char* to, size_t room) {
  File* f = Get(fd);
  if (!f) return -L_EBADF;
  long used = 0;
  if (f->kind != kDirectory) used = -L_ENOTDIR;
  else for (;;) {
    char name[260];
    int directory = 1, index = (int)f->position;
    if (index < 2) strcpy(name, index ? ".." : ".");
    else {
      int r = vsk_port_readdir(f->handle, index - 2, name, sizeof name, &directory);
      if (r <= 0) { if (r < 0 && !used) used = r; break; }
    }
    size_t n = strlen(name) + 1, size = (19 + n + 7) & ~7u;
    if (used + size > room) { if (!used) used = -L_EINVAL; break; }
    char* e = to + used;
    uint64_t ino = Hash(name); int64_t off = index + 1; uint16_t len = (uint16_t)size;
    memset(e, 0, size); memcpy(e, &ino, 8); memcpy(e + 8, &off, 8); memcpy(e + 16, &len, 2); e[18] = directory ? 4 : 8; memcpy(e + 19, name, n);
    used += size; f->position++;
  }
  Put(f);
  return used;
}

long Seek(File* f, vsk_i64 offset, int whence, vsk_i64* result) {
  if (f->kind == kDirectory && whence == 0) { f->position = offset; *result = offset; return 0; }
  if (f->kind != kFile && f->kind != kText && f->kind != kMemory) return f->kind == kNull ? (*result = 0) : -L_ESPIPE;
  vsk_i64 base = 0;
  if (whence == 1) base = f->position;
  if (whence == 2) { l_stat64 st; int r = StatFile(f, &st); if (r < 0) return r; base = st.st_size; }
  if (whence > 2 || base + offset < 0) return -L_EINVAL;
  *result = f->position = base + offset;
  return 0;
}

// ---- waiting for many ------------------------------------------------------------------------

long EpollControl(int ep, int op, int fd, const l_epoll_event* event) {
  File* e = Get(ep);
  File* f = Get(fd);
  long r = 0;
  if (!e || !f) r = -L_EBADF;
  else if (e->kind != kEpoll || e == f) r = -L_EINVAL;
  else {
    Watch* fresh = op == 1 ? (Watch*)Alloc(sizeof(Watch)) : NULL;
    VskGuard guard(&g_lock);
    Watch* w = f->watches;
    while (w && (w->epoll != e || w->fd != fd)) w = w->next_of_file;
    if (op == 1) {
      if (w) { r = -L_EEXIST; Free(fresh); }
      else if (!fresh) r = -L_ENOMEM;
      else {
        w = fresh; w->file = f; w->epoll = e; w->fd = fd;
        w->next_of_file = f->watches; f->watches = w; w->next_of_epoll = e->epoll.watches; e->epoll.watches = w;
      }
    } else if (!w) r = -L_ENOENT;
    if (!r && op == 2) RemoveWatch(w);
    else if (!r) {
      w->events = event->events; w->data = event->data; w->disabled = false; w->changed = true;
      if (f->kind == kSocket) WatchSocket(f, w->events);
      if (Ready(f) & (w->events | L_EPOLLERR | L_EPOLLHUP))
        for (VskThread* t = e->epoll.waiting; t; t = t->next) if (!t->queued) { t->queued = 1; vsk_port_sem_post(&t->sem); }
    }
  }
  if (e) Put(e);
  if (f) Put(f);
  return r;
}

long EpollWait(int ep, l_epoll_event* events, int most, int ms) {
  File* e = Get(ep);
  if (!e) return -L_EBADF;
  if (e->kind != kEpoll || most <= 0) { Put(e); return -L_EINVAL; }
  vsk_i64 deadline = ms < 0 ? -1 : vsk_port_monotonic_ns() + (vsk_i64)ms * 1000000;
  int n = 0;
  {
    VskGuard guard(&g_lock);
    for (;;) {
      // (Those behind the last one told come first, so that none waits forever.)
      int total = 0, start = e->epoll.cursor;
      for (Watch* w = e->epoll.watches; w; w = w->next_of_epoll) total++;
      for (int round = 0; round < 2 && n < most; round++) {
        int i = 0;
        for (Watch* w = e->epoll.watches; w && n < most; w = w->next_of_epoll, i++) {
          if (round == 0 ? i < start : i >= start) continue;
          if (w->disabled || ((w->events & L_EPOLLET) && !w->changed)) continue;
          uint32_t r = Ready(w->file) & (w->events | L_EPOLLERR | L_EPOLLHUP);
          if (!r) { if (w->file->kind == kSocket) WatchSocket(w->file, w->events); continue; }
          events[n].events = r; events[n].data = w->data; n++;
          w->changed = false;
          if (w->events & L_EPOLLONESHOT) w->disabled = true;
          e->epoll.cursor = i + 1;
        }
      }
      if (e->epoll.cursor >= total) e->epoll.cursor = 0;
      if (n || ms == 0) break;
      if (!WaitIn(&e->epoll.waiting, deadline)) break;
    }
  }
  Put(e);
  return n;
}

long Poll(l_pollfd* fds, unsigned count, vsk_i64 timeout_ns) {
  if (count > 64) return -L_EINVAL;
  File* files[64];
  for (unsigned i = 0; i < count; i++) files[i] = Get(fds[i].fd);
  vsk_i64 deadline = timeout_ns < 0 ? -1 : vsk_port_monotonic_ns() + timeout_ns;
  int n = 0;
  {
    VskGuard guard(&g_lock);
    for (;;) {
      n = 0;
      for (unsigned i = 0; i < count; i++) {
        fds[i].revents = 0;
        if (fds[i].fd < 0) continue;
        if (!files[i]) fds[i].revents = 0x20;  // POLLNVAL
        else {
          fds[i].revents = (short)(Ready(files[i]) & (unsigned)(fds[i].events | L_EPOLLERR | L_EPOLLHUP));
          if (!fds[i].revents && files[i]->kind == kSocket) WatchSocket(files[i], fds[i].events);
        }
        if (fds[i].revents) n++;
      }
      if (n || timeout_ns == 0) break;
      if (!WaitIn(&g_pollers, deadline)) break;
    }
  }
  for (unsigned i = 0; i < count; i++) if (files[i]) Put(files[i]);
  return n;
}

// ---- pipes and sockets ----------------------------------------------------------------------

long NewPipes(int* fds, int flags, bool pair) {
  File* a = NewFile(kPipe, flags | (pair ? L_O_RDWR : L_O_RDONLY));
  File* b = NewFile(kPipe, flags | (pair ? L_O_RDWR : L_O_WRONLY));
  Pipe* one = (Pipe*)Alloc(sizeof(Pipe));
  Pipe* two = pair ? (Pipe*)Alloc(sizeof(Pipe)) : NULL;
  if (!a || !b || !one || (pair && !two)) { Free(a); Free(b); Free(one); Free(two); return -L_ENOMEM; }
  a->pipe.in = one; b->pipe.out = one; one->readers = one->writers = 1; one->reader = a; one->writer = b;
  if (pair) { b->pipe.in = two; a->pipe.out = two; two->readers = two->writers = 1; two->reader = b; two->writer = a; a->pipe.pair = b->pipe.pair = true; }
  int x = Install(a);
  if (x < 0) { Put(b); return x; }
  int y = Install(b);
  if (y < 0) { Close(x); return y; }
  fds[0] = x; fds[1] = y;
  return 0;
}

long NewSocket(int family, int type, int protocol) {
  File* f = NewFile(kSocket, L_O_RDWR | (type & L_O_NONBLOCK));
  if (!f) return -L_ENOMEM;
  f->socket.stream = (type & 0xf) == 1;
  // (A datagram socket can always send; a stream has to connect first.)
  f->socket.ready = f->socket.stream ? L_EPOLLHUP : L_EPOLLOUT;
  int r = vsk_port_socket(family, type & 0xf, protocol, f, &f->handle);
  if (r < 0) { f->kind = kNull; Put(f); return r; }
  return Install(f);
}

long Message(File* f, l_msghdr* m, int flags, bool out) {
  size_t size = 0;
  for (int i = 0; i < m->iovlen; i++) size += m->iov[i].size;
  char small[1600];
  char* data = m->iovlen == 1 ? (char*)m->iov[0].base : size <= sizeof small ? small : (char*)Alloc(size);
  if (!data) return -L_ENOMEM;
  if (out && m->iovlen != 1) { size_t at = 0; for (int i = 0; i < m->iovlen; i++) { memcpy(data + at, m->iov[i].base, m->iov[i].size); at += m->iov[i].size; } }
  long r;
  Handles* files = NULL;
  struct Control { uint32_t length; int level, type; int fds[1]; };
  Control* c = (Control*)m->control;
  if (f->kind == kPipe && out && c && m->controllen >= 16 && c->level == 1 && c->type == 1 && c->length >= 16 && c->length <= m->controllen) {
    int count = (c->length - 12) / 4;
    files = (Handles*)Alloc(sizeof(Handles) + count * sizeof(File*));
    if (!files) { if (data != small && m->iovlen != 1) Free(data); return -L_ENOMEM; }
    files->count = count;
    for (int i = 0; i < count; i++)
      if (!(files->files[i] = Get(c->fds[i]))) { DropHandles(files); if (data != small && m->iovlen != 1) Free(data); return -L_EBADF; }
  }
  if (f->kind == kPipe) r = out ? PipeWrite(f, data, size, !(flags & 0x40), &files) : PipeRead(f, data, size, flags & 2, !(flags & 0x40), &files);
  else r = SocketIO(f, out, data, size, flags, m->name, &m->namelen, m->namelen);
  if (!out && r > 0 && m->iovlen != 1) { size_t at = 0; for (int i = 0; i < m->iovlen && at < (size_t)r; i++) { size_t n = m->iov[i].size < r - at ? m->iov[i].size : r - at; memcpy(m->iov[i].base, data + at, n); at += n; } }
  if (!out) {
    uint32_t room = c ? m->controllen : 0;
    m->controllen = 0; m->flags = 0;
    if (f->kind == kPipe) m->namelen = 0;
    if (files) {
      int count = 0;
      while (count < files->count && 16 + count * 4u <= room) {
        int fd = Install(files->files[count]);  // (which takes the reference, also when there is no place)
        files->files[count] = NULL;
        if (fd < 0) break;
        c->fds[count++] = fd;
      }
      if (count) { c->length = 12 + count * 4; c->level = 1; c->type = 1; m->controllen = c->length; }
      if (count < files->count) m->flags |= 8;  // MSG_CTRUNC
    }
  }
  DropHandles(files);  // (what was not sent, or had no place)
  if (data != small && m->iovlen != 1) Free(data);
  return r;
}

long SocketCall(long n, int fd, long b, long c, long d, long e, long f_) {
  File* f = Get(fd);
  if (!f) return -L_EBADF;
  long r;
  if (n == N_sendmsg || n == N_recvmsg) {
    r = f->kind == kSocket || f->kind == kPipe ? Message(f, (l_msghdr*)b, (int)c, n == N_sendmsg) : -L_ENOTSOCK;
  } else if (f->kind == kPipe) {  // socketpair()
    if (n == N_send || n == N_sendto) r = PipeWrite(f, (char*)b, c, !(d & 0x40));
    else if (n == N_recv || n == N_recvfrom) r = PipeRead(f, (char*)b, c, d & 2, !(d & 0x40));
    else if (n == N_shutdown) r = PipeShutdown(f, b);
    else r = n == N_setsockopt ? 0 : -L_EOPNOTSUPP;
  } else if (f->kind != kSocket) {
    r = -L_ENOTSOCK;
  } else switch (n) {
    case N_bind: r = vsk_port_bind(f->handle, (void*)b, c); break;
    case N_connect: {
      { VskGuard guard(&g_lock); if (f->socket.stream) f->socket.ready = 0; }
      r = vsk_port_connect(f->handle, (void*)b, c);
      VskGuard guard(&g_lock);
      if (r == 0) f->socket.ready |= L_EPOLLOUT;
      if (r == -L_EINPROGRESS && !(f->flags & L_O_NONBLOCK)) {
        while (!f->socket.ready) WaitIn(&g_pollers, -1);
        int error = 0; unsigned size = 4;
        vsk_port_getsockopt(f->handle, 1, 4, &error, &size);
        r = -error;
      }
      break;
    }
    case N_listen: r = vsk_port_listen(f->handle, b); break;
    case N_accept: case N_accept4: {
      File* s = NewFile(kSocket, L_O_RDWR | (n == N_accept4 ? d & L_O_NONBLOCK : 0));
      if (!s) { r = -L_ENOMEM; break; }
      s->socket.stream = true; s->socket.ready = L_EPOLLOUT;
      { VskGuard guard(&g_lock); f->socket.ready &= ~L_EPOLLIN; }
      r = vsk_port_accept(f->handle, s, &s->handle);
      if (r < 0) {
        s->kind = kNull; Put(s);
        VskGuard guard(&g_lock);
        if (r == -L_EAGAIN) WatchSocket(f, L_EPOLLIN);
      } else {
        if (b && c) vsk_port_sockname(s->handle, 1, (void*)b, (unsigned*)c);
        r = Install(s);
      }
      break;
    }
    case N_getsockname: r = vsk_port_sockname(f->handle, 0, (void*)b, (unsigned*)c); break;
    case N_getpeername: r = vsk_port_sockname(f->handle, 1, (void*)b, (unsigned*)c); break;
    case N_send: r = SocketIO(f, true, (void*)b, c, d, NULL, NULL, 0); break;
    case N_sendto: r = SocketIO(f, true, (void*)b, c, d, (void*)e, NULL, f_); break;
    case N_recv: r = SocketIO(f, false, (void*)b, c, d, NULL, NULL, 0); break;
    case N_recvfrom: r = SocketIO(f, false, (void*)b, c, d, (void*)e, (unsigned*)f_, 0); break;
    case N_shutdown: r = vsk_port_shutdown(f->handle, b); break;
    case N_setsockopt: r = vsk_port_setsockopt(f->handle, b, c, (void*)d, e); break;
    case N_getsockopt: r = vsk_port_getsockopt(f->handle, b, c, (void*)d, (unsigned*)e); break;
    default: r = -L_ENOSYS;
  }
  Put(f);
  return r;
}

long Control(int fd, int command, long value) {
  File* f = Get(fd);
  if (!f) return -L_EBADF;
  long r = 0;
  switch (command) {
    case 0: case 1030: {  // F_DUPFD, F_DUPFD_CLOEXEC
      r = Install(f, value);
      return r;  // (the reference is the new number's)
    }
    case 1: r = 1; break;
    case 2: break;
    case 3: r = f->flags & ~L_O_CLOEXEC; break;
    case 4: f->flags = (f->flags & ~(L_O_NONBLOCK | L_O_APPEND)) | (value & (L_O_NONBLOCK | L_O_APPEND)); break;
    case 5: case 12: case 36: *(short*)value = 2; break;  // F_GETLK: F_UNLCK
    case 6: case 7: case 13: case 14: case 37: case 38: break;
    case 1033: case 1034: break;  // seals
    default: r = -L_EINVAL;
  }
  Put(f);
  return r;
}

long Truncate(int fd, vsk_i64 size) {
  File* f = Get(fd);
  if (!f) return -L_EBADF;
  long r = f->kind == kMemory ? vsk_shared_resize(f->shared, (size_t)size) : f->kind == kFile ? vsk_port_truncate(f->handle, size) : -L_EINVAL;
  Put(f);
  return r;
}

long WithPath(long n, int at, const char* path, long c, long d) {
  char full[512], other[512];
  int r = FullPath(at, path, full, sizeof full);
  if (r < 0) return r;
  switch (n) {
    case N_mkdirat: return Special(full) ? -L_EACCES : vsk_port_mkdir(full);
    case N_unlinkat: return Special(full) ? -L_EACCES : vsk_port_unlink(full, (c & 0x200) != 0);
    case N_renameat:
      r = FullPath(c, (const char*)d, other, sizeof other);
      return r < 0 ? r : vsk_port_rename(full, other);
    case N_faccessat: { l_stat64 st; return StatPath(-100, full, &st, 0); }
    case N_chdir: {
      l_stat64 st;
      r = StatPath(-100, full, &st, 0);
      if (r < 0) return r;
      if (strlen(full) >= sizeof g_directory) return -L_ENAMETOOLONG;
      VskGuard guard(&g_lock);
      strcpy(g_directory, full);
      return 0;
    }
    case N_statfs64: {
      vsk_i64 size = 0, free = 0;
      r = vsk_port_volume(full, &size, &free);
      if (r < 0) return r;
      l_statfs64* s = (l_statfs64*)c;
      memset(s, 0, sizeof *s);
      s->type = 0x4d44; s->bsize = s->frsize = 4096; s->blocks = size / 4096; s->bfree = s->bavail = free / 4096; s->namelen = 255;
      return 0;
    }
  }
  return -L_ENOSYS;
}

vsk_i64 Time64(const l_timespec64* t) { return t ? t->tv_sec * 1000000000ll + (int32_t)t->tv_nsec : -1; }

}  // namespace

int vsk_files_init() {
  vsk_port_lock_init(&g_lock);
  g_files[0] = NewFile(kNull, L_O_RDONLY);
  g_files[1] = NewFile(kLog, L_O_WRONLY);
  g_files[2] = NewFile(kLog, L_O_WRONLY);
  return 0;
}

void vsk_socket_ready(void* cookie, unsigned mask) {
  VskGuard guard(&g_lock);
  File* f = (File*)cookie;
  if ((mask & L_EPOLLOUT) && f->socket.stream) f->socket.ready &= ~L_EPOLLHUP;
  f->socket.ready |= mask;
  Changed(f);
}

VskShared* vsk_fd_shared(int fd) {
  VskGuard guard(&g_lock);
  return fd >= 0 && fd < kMostFiles && g_files[fd] && g_files[fd]->kind == kMemory ? g_files[fd]->shared : NULL;
}

bool vsk_fd_font(int fd, char* to, size_t room) {
  File* f = Get(fd);
  if (!f) return false;
  size_t n = strlen(f->path);
  bool font = f->kind == kFile && (f->flags & 3) == 0 && n > 4 && n < room &&
              (!strcasecmp(f->path + n - 4, ".ttf") || !strcasecmp(f->path + n - 4, ".otf") || !strcasecmp(f->path + n - 4, ".ttc"));
  if (font) memcpy(to, f->path, n + 1);
  Put(f);
  return font;
}

void vsk_shared_drop(VskShared* shared) {
  if (__sync_sub_and_fetch(&shared->count, 1)) return;
  vsk_shared_free_pages(shared);
  Free(shared);
}

long vsk_fd_pread(int fd, void* to, size_t size, vsk_i64 at) {
  File* f = Get(fd);
  if (!f) return -L_EBADF;
  long r = ReadAt(f, to, size, at);
  Put(f);
  return r;
}

#define WITH(fd_, expression) ({ File* f = Get(fd_); long r_ = -L_EBADF; if (f) { r_ = (expression); Put(f); } r_; })
#define OFFSET(low, high) ((vsk_i64)(((vsk_u64)(uint32_t)(high) << 32) | (uint32_t)(low)))

long vsk_files_call(long n, long a, long b, long c, long d, long e, long f_) {
  switch (n) {
    case N_read: return WITH(a, Read(f, (void*)b, c));
    case N_write: return WITH(a, Write(f, (void*)b, c));
    case N_readv: return Vector(a, (l_iovec*)b, c, false);
    case N_writev: return Vector(a, (l_iovec*)b, c, true);
    case N_pread64: return WITH(a, ReadAt(f, (void*)b, c, OFFSET(e, f_)));
    case N_pwrite64: return WITH(a, WriteAt(f, (void*)b, c, OFFSET(e, f_)));
    case N_open: return Open(-100, (char*)a, b);
    case N_openat: return Open(a, (char*)b, c);
    case N_close: return Close(a);
    case N_lseek: { vsk_i64 at = 0; long r = WITH(a, Seek(f, b, c, &at)); return r < 0 ? r : (long)at; }
    case N__llseek: return WITH(a, Seek(f, OFFSET(c, b), e, (vsk_i64*)d));
    case N_fstat64: return WITH(a, StatFile(f, (l_stat64*)b));
    case N_stat64: case N_lstat64: return StatPath(-100, (char*)a, (l_stat64*)b, 0);
    case N_fstatat64: return StatPath(a, (char*)b, (l_stat64*)c, d);
    case N_statx: return Statx(a, (char*)b, c, (l_statx*)e);
    case N_getdents64: return ReadDirectory(a, (char*)b, c);
    case N_access: return WithPath(N_faccessat, -100, (char*)a, 0, 0);
    case N_faccessat: case N_faccessat2: return WithPath(N_faccessat, a, (char*)b, 0, 0);
    case N_unlink: return WithPath(N_unlinkat, -100, (char*)a, 0, 0);
    case N_rmdir: return WithPath(N_unlinkat, -100, (char*)a, 0x200, 0);
    case N_unlinkat: return WithPath(n, a, (char*)b, c, 0);
    case N_mkdir: return WithPath(N_mkdirat, -100, (char*)a, 0, 0);
    case N_mkdirat: return WithPath(n, a, (char*)b, 0, 0);
    case N_rename: return WithPath(N_renameat, -100, (char*)a, -100, b);
    case N_renameat: case N_renameat2: return WithPath(N_renameat, a, (char*)b, c, d);
    case N_chdir: return WithPath(n, -100, (char*)a, 0, 0);
    case N_statfs64: return WithPath(n, -100, (char*)a, c, 0);
    case N_fstatfs64: return WITH(a, WithPath(N_statfs64, -100, f->path[0] ? f->path : "/", c, 0));
    case N_readlink: case N_readlinkat: {
      // The engine asks where it is, to look for files beside it.
      const char* path = (const char*)(n == N_readlink ? a : b);
      char* to = (char*)(n == N_readlink ? b : c);
      long room = n == N_readlink ? c : d;
      static const char kSelf[] = "/app/venetium";
      if (strcmp(path, "/proc/self/exe")) return -L_EINVAL;
      long k = (long)sizeof kSelf - 1 < room ? (long)sizeof kSelf - 1 : room;
      memcpy(to, kSelf, k);
      return k;
    }
    case N_symlink: return -L_EPERM;
    case N_getcwd: { VskGuard guard(&g_lock); size_t k = strlen(g_directory) + 1; if (k > (size_t)b) return -L_ERANGE; memcpy((void*)a, g_directory, k); return k; }
    case N_umask: { int old = g_umask; g_umask = a; return old; }
    case N_ftruncate: return Truncate(a, b);
    case N_ftruncate64: return Truncate(a, OFFSET(c, d));
    case N_fallocate: {  // (it only grows a file)
      if (b) return -L_EOPNOTSUPP;
      l_stat64 st; vsk_i64 end = OFFSET(c, d) + OFFSET(e, f_); long r = WITH(a, StatFile(f, &st));
      return r < 0 ? r : end > st.st_size ? Truncate(a, end) : 0;
    }
    case N_fsync: case N_fdatasync: return WITH(a, f->kind == kFile ? vsk_port_fsync(f->handle) : 0);
    case N_flock: case N_lchown32: case N_fchown32: case N_chown32: case N_fchmod: case N_fchmodat: case N_fadvise: case N_utimensat: case N_utimensat_time64: return 0;
    case N_fcntl64: return Control(a, b, c);
    case N_ioctl:
      if (b == 0x5421) return WITH(a, (f->flags = *(int*)c ? f->flags | L_O_NONBLOCK : f->flags & ~L_O_NONBLOCK, 0));  // FIONBIO
      // FIONREAD: how much there is to read. (Sound's two ends ask each other so.)
      if (b == 0x541B) return WITH(a, f->kind == kPipe && f->pipe.in ? (*(int*)c = (int)f->pipe.in->count, 0) : -L_ENOTTY);
      // The log is a terminal: the libc then writes line by line.
      if (b == 0x5413) return WITH(a, f->kind == kLog ? (memset((void*)c, 0, 8), 0) : -L_ENOTTY);  // TIOCGWINSZ
      return -L_ENOTTY;
    case N_dup: return Control(a, 0, 0);
    case N_dup2: case N_dup3: {
      if (a == b) return n == N_dup2 ? b : -L_EINVAL;
      if (b < 0 || b >= kMostFiles) return -L_EBADF;
      File* f = Get(a);
      if (!f) return -L_EBADF;
      Close(b);
      VskGuard guard(&g_lock);
      g_files[b] = f;
      return b;
    }
    case N_pipe: return NewPipes((int*)a, 0, false);
    case N_pipe2: return NewPipes((int*)a, b, false);
    case N_socketpair: return NewPipes((int*)d, b & L_O_NONBLOCK, true);
    case N_eventfd2: { File* f = NewFile(kEvent, L_O_RDWR | (b & L_O_NONBLOCK)); if (f) { f->event.count = (unsigned)a; f->event.semaphore = b & 1; } return Install(f); }
    case N_memfd_create: {
      File* f = NewFile(kMemory, L_O_RDWR);
      if (!f) return -L_ENOMEM;
      f->shared = (VskShared*)Alloc(sizeof(VskShared));
      if (!f->shared) { f->kind = kNull; Put(f); return -L_ENOMEM; }
      f->shared->count = 1;
      return Install(f);
    }
    case N_epoll_create: case N_epoll_create1: return Install(NewFile(kEpoll, 0));
    case N_epoll_ctl: return EpollControl(a, b, c, (l_epoll_event*)d);
    case N_epoll_wait: case N_epoll_pwait: return EpollWait(a, (l_epoll_event*)b, c, d);
    case N_poll: return Poll((l_pollfd*)a, b, c < 0 ? -1 : c * 1000000ll);
    case N_ppoll_time64: return Poll((l_pollfd*)a, b, Time64((l_timespec64*)c));
    case N_ppoll: { l_timespec32* t = (l_timespec32*)c; return Poll((l_pollfd*)a, b, t ? t->tv_sec * 1000000000ll + t->tv_nsec : -1); }
    case N_socket: return NewSocket(a, b, c);
    case N_inotify_init: case N_inotify_init1: return -L_ENOSYS;
  }
  if (n >= N_bind && n <= N_recvmsg) return SocketCall(n, a, b, c, d, e, f_);
  if (n == N_accept4) return SocketCall(n, a, b, c, d, e, f_);
  return -L_ENOSYS;
}
