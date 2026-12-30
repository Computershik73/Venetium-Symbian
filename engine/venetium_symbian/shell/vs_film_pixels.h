// Copyright 2026 The Venetium-symbian Authors. GPL-3.0 (see LICENSE).
//
// A film's picture on its way to the screen: planes of light and color as they come
// from the decoder, in memory that was made for red, green and blue. The graphics
// chip makes colors of them (vs_screen.cc): the processor would need a third of its
// time for that, and the bus for four bytes a pixel where one and a half do.
#ifndef VENETIUM_SYMBIAN_SHELL_VS_FILM_PIXELS_H_
#define VENETIUM_SYMBIAN_SHELL_VS_FILM_PIXELS_H_

#include <stdint.h>
#include <string.h>

#include <algorithm>
#include <atomic>

#include "base/compiler_specific.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "third_party/skia/include/core/SkImage.h"
#include "third_party/skia/include/core/SkPixmap.h"

namespace venetium {

// The chip draws, so that pictures may come so.
inline std::atomic<bool> g_film_planes{false};
// (vs_screen.cc.) Calls |open| while none of the page is in the chip's memory: a film's
// decoder wants 10 MB of its 32 in one piece, and pages' tiles lie all over it. Null:
// there is no chip. From any thread but the one that draws, which waits for it.
inline std::atomic<void (*)(void (*open)(void*), void* what)> g_with_room{nullptr};

// Where a film's time goes, in us since it was last told (vs_film_decoder.cc).
struct FilmTimes {
  std::atomic<int> kept{0}, kept_us{0};    // pictures copied to where viz finds them
  std::atomic<int> drawn{0}, drawn_us{0};  // and given to the chip
  std::atomic<int> drawn_cpu_us{0};
};
inline FilmTimes g_film_times;

struct FilmPixels {
  uint32_t mark[4];
  int width, height;  // of the light
  int stride;         // of the light, in bytes; of the colors half of it
  int kind;           // 0: BT.601, 1: BT.709; and 2: the whole range, 0 to 255
};
inline constexpr uint32_t kFilmMark[4] = {0x5653464c, 0x9d2c5681, 0x3a7f11e6, 0xefc60000};

// (Memory for few pixels has no room for the head.)
inline bool FilmFits(int width, int height, size_t bytes) {
  const size_t stride = (width + 7) & ~7;
  return width >= 16 && height >= 16 && sizeof(FilmPixels) + stride * (height + 1) * 3 / 2 <= bytes;
}
inline const FilmPixels* AsFilm(const SkPixmap& pixels) {
  if (!pixels.addr() || pixels.computeByteSize() < sizeof(FilmPixels) || memcmp(pixels.addr(), kFilmMark, sizeof kFilmMark)) {
    return nullptr;
  }
  return static_cast<const FilmPixels*>(pixels.addr());
}
inline const uint8_t* FilmPlane(const FilmPixels* film, int plane) {
  const uint8_t* y = UNSAFE_TODO(reinterpret_cast<const uint8_t*>(film + 1));
  const int size = film->stride * film->height, color = film->stride / 2 * ((film->height + 1) / 2);
  return UNSAFE_TODO(y + (plane > 0 ? size : 0) + (plane > 1 ? color : 0));
}

// Red, green and blue after all: for a frame the processor draws (one that is copied,
// or has round corners).
inline sk_sp<SkImage> FilmImage(const FilmPixels* film, const SkImageInfo& info) {
  SkBitmap bitmap;
  bitmap.allocPixels(info);
  const bool whole = film->kind & 2, hd = film->kind & 1;
  const int light = whole ? 256 : 298, r = whole ? (hd ? 403 : 359) : (hd ? 459 : 409), g1 = whole ? (hd ? 48 : 88) : (hd ? 55 : 100),
            g2 = whole ? (hd ? 120 : 183) : (hd ? 136 : 208), b = whole ? (hd ? 475 : 454) : (hd ? 541 : 516), dark = whole ? 0 : 16;
  auto byte = [](int v) { return static_cast<uint32_t>(std::clamp(v >> 8, 0, 255)); };
  for (int y = 0; y < std::min(film->height, info.height()); ++y) {
    UNSAFE_TODO({
      const uint8_t* l = FilmPlane(film, 0) + y * film->stride;
      const uint8_t* u = FilmPlane(film, 1) + y / 2 * (film->stride / 2);
      const uint8_t* v = FilmPlane(film, 2) + y / 2 * (film->stride / 2);
      uint32_t* to = bitmap.getAddr32(0, y);
      for (int x = 0; x < std::min(film->width, info.width()); ++x) {
        const int base = (l[x] - dark) * light + 128, cb = u[x / 2] - 128, cr = v[x / 2] - 128;
        to[x] = 0xff000000u | byte(base + r * cr) << 16 | byte(base - g1 * cb - g2 * cr) << 8 | byte(base + b * cb);
      }
    });
  }
  bitmap.setImmutable();
  return bitmap.asImage();
}

}  // namespace venetium

#endif  // VENETIUM_SYMBIAN_SHELL_VS_FILM_PIXELS_H_
