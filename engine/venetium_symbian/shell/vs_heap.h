// Copyright 2026 The Venetium-symbian Authors. GPL-3.0 (see LICENSE).
// Who holds the memory: with --vs-heap every allocation of 4 KB and more, and one in 32 KB
// of the smaller ones, is remembered with the addresses on its stack until it is freed.
// The line "memory" of app/venetium/remote.h then also writes them to heap.txt in the home, for
// tools/heap.py to add up. Takes some MB itself, and time: for trying things only.

#ifndef VENETIUM_SYMBIAN_SHELL_VS_HEAP_H_
#define VENETIUM_SYMBIAN_SHELL_VS_HEAP_H_

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/mman.h>

#include <algorithm>
#include <atomic>
#include <string>
#include <tuple>

#include "base/allocator/dispatcher/dispatcher.h"
#include "base/allocator/dispatcher/notification_data.h"
#include "base/compiler_specific.h"
#include "base/logging.h"
#include "base/no_destructor.h"
#include "base/synchronization/lock.h"

// (Before the code, and near its end: libc/image.ld.)
extern "C" char __init_array_start[];
extern "C" char vs_entry[];

namespace venetium {

class Heap {
 public:
  static Heap& Get() {
    static base::NoDestructor<Heap> heap;
    return *heap;
  }

  void Start() {
    void* memory = mmap(nullptr, sizeof(Entry) * kEntries, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (memory == MAP_FAILED) {
      LOG(ERROR) << "vs: no memory to count memory in";
      return;
    }
    entries_ = static_cast<Entry*>(memory);
    LOG(WARNING) << "vs: counting who takes memory";
    base::allocator::dispatcher::Dispatcher::GetInstance().Initialize(std::make_tuple(this));
  }

  // base::allocator::dispatcher's observer:
  void OnAllocation(const base::allocator::dispatcher::AllocationNotificationData& data) {
    const uint32_t size = static_cast<uint32_t>(data.size());
    uint32_t weight = size;
    if (size < 4096) {
      // (Whole steps that this one goes over.)
      const uint32_t before = small_.fetch_add(size, std::memory_order_relaxed);
      if (before / kStep == (before + size) / kStep) {
        return;
      }
      weight = kStep;
    }
    base::AutoLock hold(lock_);
    UNSAFE_TODO({
      const uint32_t address = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(data.address()));
      for (uint32_t i = 0, at = Place(address); i < 64; ++i, at = (at + 1) % kEntries) {
        Entry& entry = entries_[at];
        if (entry.address.load(std::memory_order_relaxed) > 1) {
          continue;
        }
        entry.weight = weight;
        entry.size = size;
        const uintptr_t* word = static_cast<uintptr_t*>(__builtin_frame_address(0));
        const uintptr_t slot = reinterpret_cast<uintptr_t>(word) & ~uintptr_t{kStackSlot - 1};
        const uintptr_t* end = std::min<const uintptr_t*>(word + 700, reinterpret_cast<uintptr_t*>(slot + reinterpret_cast<uintptr_t*>(slot)[1]));
        const uintptr_t low = reinterpret_cast<uintptr_t>(__init_array_start), high = reinterpret_cast<uintptr_t>(vs_entry) + 0x100000;
        int count = 0;
        for (; word < end && count < kWay; ++word) {
          if (*word > low && *word < high) {
            entry.way[count++] = static_cast<uint32_t>(*word);
          }
        }
        for (; count < kWay; ++count) {
          entry.way[count] = 0;
        }
        entry.address.store(address, std::memory_order_relaxed);
        return;
      }
    });
  }
  void OnFree(const base::allocator::dispatcher::FreeNotificationData& data) {
    const uint32_t address = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(data.address()));
    UNSAFE_TODO({
      for (uint32_t i = 0, at = Place(address); i < 64; ++i, at = (at + 1) % kEntries) {
        const uint32_t there = entries_[at].address.load(std::memory_order_relaxed);
        if (there == address) {
          base::AutoLock hold(lock_);
          entries_[at].address.store(1, std::memory_order_relaxed);  // (was used: the search goes on past it)
          return;
        }
        if (!there) {
          return;
        }
      }
    });
  }

  void Tell() {
    if (!entries_) {
      return;
    }
    const char* home = getenv("HOME");
    const std::string path = std::string(home ? home : "") + "/heap.txt";
    FILE* file = fopen(path.c_str(), "w");
    if (!file) {
      LOG(ERROR) << "vs: cannot write " << path;
      return;
    }
    fprintf(file, "%x\n", static_cast<uint32_t>(reinterpret_cast<uintptr_t>(vs_entry)));
    UNSAFE_TODO({
      for (uint32_t i = 0; i < kEntries; ++i) {
        const Entry& entry = entries_[i];
        if (entry.address.load(std::memory_order_relaxed) > 1) {
          fprintf(file, "%u %u", entry.weight, entry.size);
          for (int j = 0; j < kWay && entry.way[j]; ++j) {
            fprintf(file, " %x", entry.way[j]);
          }
          fprintf(file, "\n");
        }
      }
    });
    fclose(file);
  }

 private:
  static constexpr uint32_t kEntries = 65536, kStep = 32768;
  static constexpr int kWay = 40;
  static constexpr uintptr_t kStackSlot = 0x100000;  // (VS_STACK_SLOT of host/kernel/vsk.h; its second word: how much is there)
  struct Entry {
    std::atomic<uint32_t> address;
    uint32_t weight, size;
    uint32_t way[kWay];
  };
  static uint32_t Place(uint32_t address) { return (address >> 4) * 2654435761u >> 16; }

  Entry* entries_ = nullptr;
  std::atomic<uint32_t> small_{0};
  base::Lock lock_;
};

}  // namespace venetium

#endif  // VENETIUM_SYMBIAN_SHELL_VS_HEAP_H_
