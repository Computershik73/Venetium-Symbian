// Copyright 2026 The Venetium-symbian Authors. GPL-3.0 (see LICENSE).
// A picture out of the decoder's memory, and no larger than the screen. That memory is
// slow to read (not in the cache), a hundred times slower byte by byte: so whole rows are
// fetched into a buffer first, from an even address on, and only those that are needed.
// (No Chromium in here: tests/film-copy-test.cc is built by itself.)

#ifndef VENETIUM_SYMBIAN_MEDIA_VS_FILM_COPY_H_
#define VENETIUM_SYMBIAN_MEDIA_VS_FILM_COPY_H_

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#if defined(__clang__)
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wunknown-warning-option"
#pragma clang diagnostic ignored "-Wunsafe-buffer-usage"
#pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
#endif

namespace venetium {

class FilmCopy {
 public:
  enum Less { kWhole, kThreeQuarters, kHalf };
  // The screen of these phones has 640 pixels.
  static Less LessFor(int width) { return width > 900 ? kHalf : width > 656 ? kThreeQuarters : kWhole; }
  // Even, for the colors.
  static int Size(int size, Less less) {
    return less == kHalf ? size / 4 * 2 : less == kThreeQuarters ? (size * 3 + 4) / 8 * 2 : size;
  }

  // One plane; |width|, |height|: of |to|, whose rows begin where four divides.
  void Plane(const uint8_t* from, int from_stride, int from_width, int from_height, uint8_t* to, int to_stride, int width, int height,
             Less less) {
    if (less == kWhole && !(reinterpret_cast<uintptr_t>(from) & 31) && !(from_stride & 31) && from_stride == to_stride) {
      Burst(to, from, static_cast<size_t>(from_stride) * height);
      return;
    }
    for (int y = 0; y < height; ++y, to += to_stride) {
      Warm();
      if (less == kWhole) {
        Burst(to, Fetch(from + y * from_stride, width, 0), width);
        continue;
      }
      if (less == kHalf) {
        Halve(Fetch(from + Row(y * 2, from_height) * from_stride, from_width, 0), out_, width);
      } else {
        // Four rows are three: the two in the middle are one.
        const int row = y / 3 * 4 + (y % 3) + (y % 3 == 2);
        const uint8_t* a = Fetch(from + Row(row, from_height) * from_stride, from_width, 0);
        if (y % 3 == 1) {
          const uint8_t* b = Fetch(from + Row(row + 1, from_height) * from_stride, from_width, 1);
          a = Between(a, b, from_width);
        }
        ThreeOfFour(a, out_, width);
      }
      Burst(to, out_, width);
    }
  }

  // |to| at the start of 32 bytes, |from| too or where four divides. That memory is not in the cache at all: each reading of
  // it is a way to the RAM and back, so eight words at a time.
  static void Burst(uint8_t* to, const uint8_t* from, size_t bytes) {
#if defined(__arm__)
    size_t lines = bytes / 32;
    if (lines) {
      __asm__ volatile(
          "1: ldmia %1!, {r3, r4, r5, r6, r8, r9, r10, r12}\n"
          "subs %2, %2, #1\n"
          "stmia %0!, {r3, r4, r5, r6, r8, r9, r10, r12}\n"
          "bne 1b\n"
          : "+r"(to), "+r"(from), "+r"(lines)
          :
          : "r3", "r4", "r5", "r6", "r8", "r9", "r10", "r12", "cc", "memory");
    }
    bytes %= 32;
#endif
    memcpy(to, from, bytes);
  }

 private:
  static constexpr int kMost = 1984;
  // ARM11 has nothing in its cache that was only written: every byte would be a way to the
  // RAM. What is read is there, and stays.
  void Warm() {
    for (size_t i = 0; i < sizeof rows_; i += 32) {
      static_cast<void>(*static_cast<volatile uint8_t*>(&rows_[0][0] + i));
    }
    for (size_t i = 0; i < sizeof out_; i += 32) {
      static_cast<void>(*static_cast<volatile uint8_t*>(out_ + i));
    }
  }
  static int Row(int row, int height) { return row < height ? row : height - 1; }

  const uint8_t* Fetch(const uint8_t* from, int width, int which) {
    const size_t before = reinterpret_cast<uintptr_t>(from) & 31;
    size_t bytes = before + width;
    if (bytes > kMost) {
      bytes = kMost;
    }
    // (No more than the row, what is before it in the same 32 bytes, and what is behind.)
    Burst(rows_[which], from - before, bytes);
    uint8_t* row = rows_[which] + before;
    if (before & 3) {
      row = static_cast<uint8_t*>(memmove(rows_[which] + (before & ~3), row, width));
    }
    // Past its end it is as at its end.
    memset(row + width, row[width - 1], 24);
    return row;
  }


  // Words of four pixels, where four divides. (Not by memcpy(): that was a call for each.)
  typedef uint32_t __attribute__((__may_alias__)) Four;

  // Four at a time: what lies in the middle of two.
  static uint32_t Mean(uint32_t a, uint32_t b) {
#if defined(__arm__)
    uint32_t mean;
    __asm__("uhadd8 %0, %1, %2" : "=r"(mean) : "r"(a), "r"(b));
    return mean;
#else
    return (a & b) + ((a ^ b) >> 1 & 0x7f7f7f7f);
#endif
  }

  // Pairs of pixels are one.
  static void Halve(const uint8_t* from, uint8_t* to, int width) {
    const Four* f = reinterpret_cast<const Four*>(from);
    Four* t = reinterpret_cast<Four*>(to);
    for (int x = 0; x < width; x += 4, f += 2) {
      const uint32_t a = f[0], b = f[1];
      const uint32_t c = Mean(a, a >> 8) & 0xff00ff, d = Mean(b, b >> 8) & 0xff00ff;
      *t++ = ((c | c >> 8) & 0xffff) | (d | d >> 8) << 16;
    }
  }

  const uint8_t* Between(const uint8_t* a, const uint8_t* b, int width) {
    const Four* f = reinterpret_cast<const Four*>(a);
    const Four* g = reinterpret_cast<const Four*>(b);
    Four* t = reinterpret_cast<Four*>(rows_[2]);
    for (int x = 0; x < width + 8; x += 4) {
      *t++ = Mean(*f++, *g++);
    }
    return rows_[2];
  }

  // Four pixels, a to d, are three, each of what it covers: a a a b, b c, c d d d.
  static uint32_t Three(uint32_t w) {
    const uint32_t next = w >> 8, mean = Mean(w, next);
    return (Mean(mean, w) & 0xff) | (mean & 0xff00) | (Mean(mean, next) & 0xff0000);
  }
  static void ThreeOfFour(const uint8_t* from, uint8_t* to, int width) {
    const Four* f = reinterpret_cast<const Four*>(from);
    Four* t = reinterpret_cast<Four*>(to);
    for (int x = 0; x < width; x += 12, f += 4, t += 3) {
      const uint32_t a = Three(f[0]), b = Three(f[1]), c = Three(f[2]), d = Three(f[3]);
      t[0] = a | b << 24;
      t[1] = b >> 8 | c << 16;
      t[2] = c >> 16 | d << 8;
    }
  }

  alignas(32) uint8_t rows_[3][kMost + 64];
  alignas(32) uint8_t out_[1024];  // (no less than 900 * 3 / 4, and 1984 / 2)
};

}  // namespace venetium

#if defined(__clang__)
#pragma clang diagnostic pop
#endif

#endif  // VENETIUM_SYMBIAN_MEDIA_VS_FILM_COPY_H_
