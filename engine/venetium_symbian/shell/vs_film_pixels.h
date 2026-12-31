// Copyright 2026 The Venetium-symbian Authors. GPL-3.0 (see LICENSE).
//
// A film's picture on its way to the screen: planes of light and color as they come
// from the decoder; the memory viz has for its red, green and blue only names it. The graphics
// chip makes colors of them (vs_screen.cc): the processor would need a third of its
// time for that, and the bus for four bytes a pixel where one and a half do.
#ifndef VENETIUM_SYMBIAN_SHELL_VS_FILM_PIXELS_H_
#define VENETIUM_SYMBIAN_SHELL_VS_FILM_PIXELS_H_

#include <stdint.h>
#include <string.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <map>
#include <utility>
#include <vector>

#include "base/compiler_specific.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/ref_counted.h"
#include "base/memory/scoped_refptr.h"
#include "base/no_destructor.h"
#include "base/synchronization/lock.h"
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
  std::atomic<int> sent_us{0};             // of |kept_us|: until the chip had them
  // Whole frames, meanwhile: how long the chip drew, and how many pixels, in thousands.
  std::atomic<int> frames{0}, chip_us{0}, pixels{0};
  std::atomic<bool> tell_frame{false};     // of what the next one is made: the log is told
};
inline FilmTimes g_film_times;

// A picture that is shown or is about to be. It belongs to the memory viz has for it
// (video_resource_updater.cc), which holds only the head below, and goes on being used for
// the next one. All in one process.
struct FilmPicture : base::RefCountedThreadSafe<FilmPicture> {
  // Of the light, and of both colors.
  std::array<const uint8_t*, 3> planes = {};
  std::array<int, 3> strides = {};
  int width = 0, height = 0;
  int kind = 0;               // 0: BT.601, 1: BT.709; and 2: the whole range, 0 to 255
  base::ScopedClosureRunner frame;  // whose planes these are, for as long as they are here
  uint64_t number = 0;        // of this picture, among all
  // The chip's, once its planes are there.
  std::array<unsigned, 3> textures = {};
  std::array<int, 3> made = {};     // how wide they are
  int made_height = 0;
  bool there = false;

  static uint64_t Next() {
    static std::atomic<uint32_t> number{0};
    return ++number;
  }

 private:
  friend class base::RefCountedThreadSafe<FilmPicture>;
  ~FilmPicture() {
    if (textures[0]) {
      base::AutoLock hold(DeadLock());
      Dead().insert(Dead().end(), textures.begin(), textures.end());
    }
  }

 public:
  // Textures nobody needs: for the thread that draws to delete.
  static base::Lock& DeadLock() {
    static base::NoDestructor<base::Lock> lock;
    return *lock;
  }
  static std::vector<unsigned>& Dead() {
    static base::NoDestructor<std::vector<unsigned>> dead;
    return *dead;
  }
};

// (vs_screen.cc.) Gives its planes to the chip, from the thread that hands it on, before viz
// wants it: the chip takes them only once it has shown a frame, and viz would wait for that.
// False: not from this thread, or there is no room; viz does it then.
inline std::atomic<bool (*)(FilmPicture& picture)> g_film_to_chip{nullptr};

struct FilmPixels {
  uint32_t mark[4];
  uint32_t picture;  // FilmPictures' number for the memory this is in
};
inline constexpr uint32_t kFilmMark[4] = {0x5653464c, 0x9d2c5681, 0x3a7f11e6, 0xefc60000};

// The pictures there are, by the memory's number.
class FilmPictures {
 public:
  static FilmPictures& Get() {
    static base::NoDestructor<FilmPictures> pictures;
    return *pictures;
  }
  uint32_t Add(scoped_refptr<FilmPicture> picture) {
    base::AutoLock hold(lock_);
    pictures_[++last_] = std::move(picture);
    return last_;
  }
  void Remove(uint32_t number) {
    scoped_refptr<FilmPicture> gone;
    base::AutoLock hold(lock_);
    const auto it = pictures_.find(number);
    if (it != pictures_.end()) {
      gone = std::move(it->second);
      pictures_.erase(it);
    }
  }
  scoped_refptr<FilmPicture> Find(uint32_t number) {
    base::AutoLock hold(lock_);
    const auto it = pictures_.find(number);
    return it == pictures_.end() ? nullptr : it->second;
  }

 private:
  base::Lock lock_;
  std::map<uint32_t, scoped_refptr<FilmPicture>> pictures_;
  uint32_t last_ = 0;
};

// (Memory for few pixels has no room for the head.)
inline bool FilmFits(int width, int height, size_t bytes) {
  return width >= 16 && height >= 16 && sizeof(FilmPixels) <= bytes;
}
inline const FilmPixels* AsFilm(const SkPixmap& pixels) {
  if (!pixels.addr() || pixels.computeByteSize() < sizeof(FilmPixels) || memcmp(pixels.addr(), kFilmMark, sizeof kFilmMark)) {
    return nullptr;
  }
  return static_cast<const FilmPixels*>(pixels.addr());
}

// Red, green and blue after all: for a frame the processor draws (one that is copied,
// or has round corners).
inline sk_sp<SkImage> FilmImage(const FilmPixels* head, const SkImageInfo& info) {
  SkBitmap bitmap;
  bitmap.allocPixels(info);
  const scoped_refptr<FilmPicture> film = FilmPictures::Get().Find(head->picture);
  if (!film) {
    bitmap.eraseColor(SK_ColorBLACK);
    bitmap.setImmutable();
    return bitmap.asImage();
  }
  const bool whole = film->kind & 2, hd = film->kind & 1;
  const int light = whole ? 256 : 298, r = whole ? (hd ? 403 : 359) : (hd ? 459 : 409), g1 = whole ? (hd ? 48 : 88) : (hd ? 55 : 100),
            g2 = whole ? (hd ? 120 : 183) : (hd ? 136 : 208), b = whole ? (hd ? 475 : 454) : (hd ? 541 : 516), dark = whole ? 0 : 16;
  auto byte = [](int v) { return static_cast<uint32_t>(std::clamp(v >> 8, 0, 255)); };
  for (int y = 0; y < std::min(film->height, info.height()); ++y) {
    UNSAFE_TODO({
      const uint8_t* l = film->planes[0] + y * film->strides[0];
      const uint8_t* u = film->planes[1] + y / 2 * film->strides[1];
      const uint8_t* v = film->planes[2] + y / 2 * film->strides[2];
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
