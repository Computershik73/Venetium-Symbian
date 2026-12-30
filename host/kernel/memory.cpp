// Copyright 2026 The Venetium-symbian Authors. GPL-3.0 (see LICENSE).
//
// mmap and its kin over one range of addresses. Memory that has not been asked
// for with a protection is only addresses; what has one is backed at once:
// Symbian gives no page at its first touch.

#include <string.h>
#include "linux_abi.h"
#include "vsk.h"

bool vsk_memory_trace;

namespace {

const size_t kPage = 4096;
const size_t kMostPages = 1u << 18;  // 1 GB

VskLock g_lock;
VskRange g_data, g_code;
size_t g_pages;
uint32_t g_used[kMostPages / 32];    // addresses given away
uint32_t g_backed[kMostPages / 32];  // of them, those with memory
size_t g_used_count, g_backed_count, g_backed_most;
size_t g_shared_count, g_stack_count;  // of the backed ones: memfds', stacks'

const size_t kMostCodePages = 1u << 13;  // 32 MB
uint32_t g_code_used[kMostCodePages / 32];
size_t g_code_pages, g_code_grown;

struct Mapping {  // of shared memory
  uintptr_t at;
  size_t size;
  VskShared* shared;
};
const int kMostMappings = 2048;
Mapping g_mappings[kMostMappings];
int g_mapping_count;

// Fonts' files. There is no memory here that a file lies behind: a mapping is a
// copy of it, and Skia maps each font twice. What nobody writes to can be one
// for all.
struct Font {
  uintptr_t at;
  size_t size;
  int count;
  char path[120];
};
Font g_fonts[48];

inline bool Bit(const uint32_t* map, size_t i) { return map[i / 32] >> (i % 32) & 1; }

void Set(uint32_t* map, size_t from, size_t count, bool to) {
  while (count) {
    size_t bit = from % 32, n = 32 - bit < count ? 32 - bit : count;
    uint32_t mask = (n == 32 ? ~0u : (1u << n) - 1) << bit;
    if (to) map[from / 32] |= mask; else map[from / 32] &= ~mask;
    from += n; count -= n;
  }
}

size_t Count(const uint32_t* map, size_t from, size_t count) {
  size_t sum = 0;
  while (count) {
    size_t bit = from % 32, n = 32 - bit < count ? 32 - bit : count;
    uint32_t mask = (n == 32 ? ~0u : (1u << n) - 1) << bit;
    sum += __builtin_popcount(map[from / 32] & mask);
    from += n; count -= n;
  }
  return sum;
}

// The next page from `i` on whose bit is (not) set, or `end`.
size_t Next(const uint32_t* map, size_t i, size_t end, bool set) {
  while (i < end) {
    uint32_t word = (set ? map[i / 32] : ~map[i / 32]) >> (i % 32);
    if (word) { i += __builtin_ctz(word); return i < end ? i : end; }
    i = (i / 32 + 1) * 32;
  }
  return end;
}

// The first run of `count` free pages whose address is a multiple of `align`.
size_t Find(const uint32_t* map, size_t pages, uintptr_t base, size_t count, size_t align, size_t from) {
  size_t i = from;
  for (;;) {
    i = Next(map, i, pages, false);
    uintptr_t at = (base + i * kPage + align - 1) & -(uintptr_t)align;
    i = (at - base) / kPage;
    if (i + count > pages) return pages;
    size_t end = Next(map, i, i + count, true);
    if (end == i + count) return i;
    i = end;
  }
}

bool InData(uintptr_t at, size_t size) { return at >= g_data.base && size <= g_data.size && at - g_data.base <= g_data.size - size; }
bool InCode(uintptr_t at, size_t size) { return g_code.size && at >= g_code.base && size <= g_code.size && at - g_code.base <= g_code.size - size; }

// Backs what of these pages is not backed yet, in as few calls as it takes.
int Back(size_t from, size_t count, bool clear_backed) {
  size_t end = from + count;
  for (size_t i = from; i < end;) {
    size_t gap = Next(g_backed, i, end, false);
    if (clear_backed && gap > i) memset((void*)(g_data.base + i * kPage), 0, (gap - i) * kPage);
    if (gap == end) break;
    size_t stop = Next(g_backed, gap, end, true);
    int r = vsk_port_commit(g_data.base + gap * kPage, (stop - gap) * kPage);
    if (r < 0) return r;
    Set(g_backed, gap, stop - gap, true);
    if (vsk_memory_trace) vsk_logf("map+ %x %u\n", (unsigned)(g_data.base + gap * kPage), (unsigned)(stop - gap));
    g_backed_count += stop - gap;
    if (g_backed_count > g_backed_most) g_backed_most = g_backed_count;
    i = stop;
  }
  return 0;
}

void Unback(size_t from, size_t count) {
  size_t end = from + count;
  for (size_t i = from; i < end;) {
    size_t first = Next(g_backed, i, end, true);
    if (first == end) break;
    size_t stop = Next(g_backed, first, end, false);
    vsk_port_decommit(g_data.base + first * kPage, (stop - first) * kPage);
    Set(g_backed, first, stop - first, false);
    if (vsk_memory_trace) vsk_logf("map- %x %u\n", (unsigned)(g_data.base + first * kPage), (unsigned)(stop - first));
    g_backed_count -= stop - first;
    i = stop;
  }
}

long MapCode(uintptr_t at, size_t count, int prot, int flags) {
  size_t i;
  if (flags & (L_MAP_FIXED | L_MAP_FIXED_NOREPLACE)) {
    i = (at - g_code.base) / kPage;
  } else {
    i = Find(g_code_used, g_code_pages, g_code.base, count, 65536, 0);
    if (i == g_code_pages) return -L_ENOMEM;
  }
  if (prot && i + count > g_code_grown) {
    int r = vsk_port_code_grow((i + count) * kPage);
    if (r < 0) return r;
    g_code_grown = i + count;
  }
  Set(g_code_used, i, count, true);
  return g_code.base + i * kPage;
}

}  // namespace

int vsk_memory_init() {
  vsk_port_lock_init(&g_lock);
  int r = vsk_port_memory(&g_data, &g_code);
  if (r < 0) return r;
  // (A page is a page from address 0 on, wherever the range begins.)
  uintptr_t base = (g_data.base + kPage - 1) & -(uintptr_t)kPage;
  g_data.size -= base - g_data.base;
  g_data.base = base;
  g_pages = g_data.size / kPage;
  if (g_pages > kMostPages) g_pages = kMostPages;
  g_data.size = g_pages * kPage;
  g_code_pages = g_code.size / kPage;
  if (g_code_pages > kMostCodePages) g_code_pages = kMostCodePages;
  return 0;
}

long vsk_mmap(uintptr_t at, size_t size, int prot, int flags, int fd, vsk_i64 offset) {
  if (!size || at % kPage) return -L_EINVAL;
  size_t count = (size + kPage - 1) / kPage;
  bool anonymous = flags & L_MAP_ANONYMOUS;
  if (!anonymous && (flags & L_MAP_SHARED)) {
    if (VskShared* shared = vsk_fd_shared(fd)) {
      VskGuard guard(&g_lock);
      if ((flags & L_MAP_FIXED) || offset % kPage || offset + (vsk_i64)size > (vsk_i64)(shared->room * kPage) || g_mapping_count == kMostMappings)
        return -L_EINVAL;
      Mapping& m = g_mappings[g_mapping_count++];
      m.at = shared->at + (uintptr_t)offset; m.size = count * kPage; m.shared = shared;
      __sync_add_and_fetch(&shared->count, 1);
      return m.at;
    }
    // (A file mapped to be written through memory: nothing would write it.)
    if (prot & L_PROT_WRITE) return -L_ENOSYS;
  }
  char font[sizeof g_fonts[0].path];
  bool is_font = !anonymous && !(prot & L_PROT_WRITE) && !(flags & (L_MAP_FIXED | L_MAP_FIXED_NOREPLACE)) && offset == 0 && vsk_fd_font(fd, font, sizeof font);
  if (is_font) {
    VskGuard guard(&g_lock);
    for (Font& f : g_fonts) if (f.count && f.size == count * kPage && !strcmp(f.path, font)) { f.count++; return f.at; }
  }
  long result;
  {
    VskGuard guard(&g_lock);
    // An address without MAP_FIXED is only a wish, and PartitionAlloc's are random:
    // one that fell among the code's was granted there, where nothing can be given
    // back and 16 MB is all there is.
    bool fixed = flags & (L_MAP_FIXED | L_MAP_FIXED_NOREPLACE);
    if ((flags & VS_MAP_CODE) || (prot & L_PROT_EXEC) || (fixed && InCode(at, count * kPage)))
      return MapCode(at, count, prot, flags);
    size_t i;
    if (flags & (L_MAP_FIXED | L_MAP_FIXED_NOREPLACE)) {
      if (!InData(at, count * kPage)) return -L_ENOMEM;
      i = (at - g_data.base) / kPage;
      if ((flags & L_MAP_FIXED_NOREPLACE) && Count(g_used, i, count)) return -L_EEXIST;
    } else {
      i = g_pages;
      if (at && InData(at, count * kPage)) {
        size_t hint = (at - g_data.base) / kPage;
        if (!Count(g_used, hint, count)) i = hint;
      }
      // What is large goes where large things go, so that it leaves whole runs.
      size_t align = count >= 512 ? 0x200000 : count >= 16 ? 0x10000 : kPage;
      if (i == g_pages) i = Find(g_used, g_pages, g_data.base, count, align, 0);
      if (i == g_pages && align > kPage) i = Find(g_used, g_pages, g_data.base, count, kPage, 0);
      if (i == g_pages) { vsk_logf("memory: no addresses for %u KB, %u of %u MB taken\n", (unsigned)(size >> 10), (unsigned)(g_used_count >> 8), (unsigned)(g_pages >> 8)); return -L_ENOMEM; }
    }
    size_t before = Count(g_used, i, count);
    if (vsk_memory_trace) vsk_logf("mmap %x %u prot %d flags %x fd %d%s\n", (unsigned)(g_data.base + i * kPage), (unsigned)count, prot, flags, fd, before ? " again" : "");
    if (prot) {
      int r = Back(i, count, true);
      if (r < 0) {
        if (!before) Unback(i, count);
        return r;
      }
    } else {
      Unback(i, count);
    }
    Set(g_used, i, count, true);
    g_used_count += count - before;
    result = g_data.base + i * kPage;
  }
  if (!anonymous) {
    long got = 0;
    while ((size_t)got < size) {
      long r = vsk_fd_pread(fd, (char*)result + got, size - got, offset + got);
      if (r <= 0) {
        if (r < 0) { vsk_munmap(result, size); return r; }
        break;
      }
      got += r;
    }
  }
  if (is_font) {
    vsk_logf("font: %s, %u KB\n", font, (unsigned)(size >> 10));
    VskGuard guard(&g_lock);
    for (Font& f : g_fonts) if (!f.count) { f.at = result; f.size = count * kPage; f.count = 1; strcpy(f.path, font); break; }
  }
  return result;
}

long vsk_munmap(uintptr_t at, size_t size) {
  if (at % kPage || !size) return -L_EINVAL;
  size_t count = (size + kPage - 1) / kPage;
  VskShared* drop = NULL;
  {
    VskGuard guard(&g_lock);
    if (InCode(at, count * kPage)) {
      Set(g_code_used, (at - g_code.base) / kPage, count, false);
      // The range has memory from its start up to one point only: what is past
      // the last code goes back (a heavy page had left 9 MB of it).
      size_t last = g_code_grown;
      while (last && !Bit(g_code_used, last - 1)) last--;
      if (g_code_grown - last >= 128 && vsk_port_code_grow(last * kPage) >= 0) g_code_grown = last;
      return 0;
    }
    if (!InData(at, count * kPage)) return -L_EINVAL;
    for (Font& f : g_fonts) if (f.count && f.at == at && f.size == count * kPage) { if (--f.count) return 0; break; }
    for (int k = g_mapping_count - 1; k >= 0; k--) {
      if (g_mappings[k].at == at && g_mappings[k].size == count * kPage) {
        drop = g_mappings[k].shared;
        g_mappings[k] = g_mappings[--g_mapping_count];
        break;
      }
    }
    if (!drop) {
      size_t i = (at - g_data.base) / kPage;
      Unback(i, count);
      g_used_count -= Count(g_used, i, count);
      Set(g_used, i, count, false);
    }
  }
  if (drop) vsk_shared_drop(drop);
  return 0;
}

long vsk_mprotect(uintptr_t at, size_t size, int prot) {
  size_t count = (size + (at % kPage) + kPage - 1) / kPage;
  at &= -(uintptr_t)kPage;
  VskGuard guard(&g_lock);
  if (InCode(at, count * kPage)) {
    size_t end = (at - g_code.base) / kPage + count;
    if (prot && end > g_code_grown) {
      int r = vsk_port_code_grow(end * kPage);
      if (r < 0) return r;
      g_code_grown = end;
    }
    return 0;
  }
  // (The image's own data, which V8 would have read-only: it stays as it is.)
  if (!InData(at, count * kPage)) return 0;
  if (vsk_memory_trace) vsk_logf("mprotect %x %u prot %d\n", (unsigned)at, (unsigned)count, prot);
  // Without a protection the pages keep what they hold: nothing here would
  // notice who touches them, and giving them up is madvise()'s to say.
  return prot ? Back((at - g_data.base) / kPage, count, false) : 0;
}

long vsk_madvise(uintptr_t at, size_t size, int advice) {
  if (advice != L_MADV_DONTNEED && advice != L_MADV_REMOVE) return 0;
  size_t count = (size + kPage - 1) / kPage;
  VskGuard guard(&g_lock);
  if (InCode(at, count * kPage)) return 0;
  if (!InData(at, count * kPage)) return -L_ENOMEM;
  // Zeros from now on. Whoever asks may touch these pages again without a word,
  // so they are backed anew at once; Symbian finds memory for such a page only
  // when it is touched. (To write zeros there would do the opposite: fetch from
  // the flash what was written out, for nothing.)
  size_t i = (at - g_data.base) / kPage, end = i + count;
  while ((i = Next(g_backed, i, end, true)) < end) {
    size_t stop = Next(g_backed, i, end, false);
    uintptr_t from = g_data.base + i * kPage;
    size_t bytes = (stop - i) * kPage;
    if (stop - i < 2 || vsk_port_decommit(from, bytes) < 0) {
      memset((void*)from, 0, bytes);
    } else {
      // (All that the engine takes waits for the lock; another program may have
      // been quicker, and lets go again.)
      for (int tries = 0; vsk_port_commit(from, bytes) < 0; tries++) {
        if (tries == 100) {
          vsk_logf("memory: %u KB given back are gone\n", (unsigned)(bytes >> 10));
          Set(g_backed, i, stop - i, false);
          g_backed_count -= stop - i;
          return -L_ENOMEM;
        }
        VskSem pause;
        vsk_port_sem_init(&pause);
        vsk_port_sem_wait(&pause, 10000);
        vsk_port_sem_free(&pause);
      }
    }
    i = stop;
  }
  return 0;
}

long vsk_mremap(uintptr_t at, size_t size, size_t new_size, int flags, uintptr_t) {
  size_t count = (size + kPage - 1) / kPage, wanted = (new_size + kPage - 1) / kPage;
  if (wanted == count) return at;
  if (wanted < count) {
    vsk_munmap(at + wanted * kPage, (count - wanted) * kPage);
    return at;
  }
  {
    VskGuard guard(&g_lock);
    if (!InData(at, count * kPage)) return -L_EFAULT;
    size_t i = (at - g_data.base) / kPage;
    if (i + wanted <= g_pages && !Count(g_used, i + count, wanted - count)) {
      int r = Back(i + count, wanted - count, true);
      if (r < 0) return r;
      Set(g_used, i + count, wanted - count, true);
      g_used_count += wanted - count;
      return at;
    }
  }
  if (!(flags & 1)) return -L_ENOMEM;
  long to = vsk_mmap(0, new_size, L_PROT_READ | L_PROT_WRITE, L_MAP_PRIVATE | L_MAP_ANONYMOUS, -1, 0);
  if (to < 0 && to > -4096) return to;
  memcpy((void*)to, (void*)at, size);
  vsk_munmap(at, size);
  return to;
}

int vsk_shared_resize(VskShared* shared, size_t size) {
  size_t count = (size + kPage - 1) / kPage;
  VskGuard guard(&g_lock);
  if (count > shared->room) {
    if (shared->room) return -L_EINVAL;  // (mapped already: it cannot move)
    size_t i = Find(g_used, g_pages, g_data.base, count, count >= 16 ? 0x10000 : kPage, 0);
    if (i == g_pages) return -L_ENOMEM;
    int r = Back(i, count, true);
    if (r < 0) { Unback(i, count); return r; }
    Set(g_used, i, count, true);
    g_used_count += count;
    shared->at = g_data.base + i * kPage;
    shared->room = count;
    g_shared_count += count;
  }
  shared->size = size;
  return 0;
}

void vsk_memory_count(VsMemory* info) {
  info->mapped = g_backed_count * kPage + g_code_grown * kPage;
  info->reserved = g_used_count * kPage;
  info->address_space = g_data.size;
}

// Gives the memory of these pages back; their addresses stay taken.
long vsk_decommit(uintptr_t at, size_t size) {
  size_t count = (size + kPage - 1) / kPage;
  VskGuard guard(&g_lock);
  if (!InData(at, count * kPage)) return -L_EINVAL;
  Unback((at - g_data.base) / kPage, count);
  return 0;
}

void vsk_shared_free_pages(VskShared* shared) {
  if (!shared->room) return;
  VskGuard guard(&g_lock);
  size_t i = (shared->at - g_data.base) / kPage;
  Unback(i, shared->room);
  g_shared_count -= shared->room;
  g_used_count -= Count(g_used, i, shared->room);
  Set(g_used, i, shared->room, false);
}

long vsk_stack_alloc(size_t size) {
  size_t slot = VS_STACK_SLOT / kPage, count = (size + kPage - 1) / kPage;
  if (count < 3 || count > slot) return -L_EINVAL;
  VskGuard guard(&g_lock);
  // From the top down, away from everything else.
  uintptr_t end = (g_data.base + g_data.size) & -(uintptr_t)VS_STACK_SLOT;
  for (uintptr_t at = end - VS_STACK_SLOT; at >= g_data.base; at -= VS_STACK_SLOT) {
    size_t i = (at - g_data.base) / kPage;
    if (Count(g_used, i, slot)) continue;
    int r = Back(i, 1, true);
    if (!r) r = Back(i + 2, count - 2, true);
    if (r < 0) { Unback(i, count); return r; }
    Set(g_used, i, slot, true);
    g_used_count += slot;
    ((uintptr_t*)at)[1] = count * kPage;
    g_stack_count += count - 1;
    return at;
  }
  return -L_ENOMEM;
}

void vsk_stack_free(uintptr_t slot) {
  size_t count = ((uintptr_t*)slot)[1] / kPage;
  vsk_munmap(slot, VS_STACK_SLOT);
  VskGuard guard(&g_lock);
  g_stack_count -= count - 1;
}

// What a page of memory is for no allocator of the engine's knows: how much of it
// lies in RAM. (One page of eight is asked for: 2 to 4 thousand calls.)
void vsk_memory_tell() {
  VskGuard guard(&g_lock);
  int kinds[6];
  unsigned counts[6], kind = 0;
  for (size_t i = 0; (i = Next(g_backed, i, g_pages, true)) < g_pages; i++) {
    if (i % 8) continue;
    int state = vsk_port_page_state(g_data.base + i * kPage);
    if (state < 0) break;
    unsigned k = 0;
    while (k < kind && kinds[k] != state) k++;
    if (k == kind) { if (kind == 6) continue; kinds[kind] = state; counts[kind++] = 0; }
    counts[k]++;
  }
  vsk_logf("memory: %u KB: stacks %u, shared %u, code %u, else %u; %u at most\n",
           (unsigned)((g_backed_count + g_code_grown) * 4), (unsigned)(g_stack_count * 4), (unsigned)(g_shared_count * 4), (unsigned)(g_code_grown * 4),
           (unsigned)((g_backed_count - g_stack_count - g_shared_count) * 4), (unsigned)(g_backed_most * 4));
  for (unsigned k = 0; k < kind; k++) vsk_logf("  %u KB of pages in state %x\n", counts[k] * 32, kinds[k]);
}
