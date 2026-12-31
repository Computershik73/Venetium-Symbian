// Copyright 2026 The Venetium-symbian Authors. GPL-3.0 (see LICENSE).
// engine/venetium_symbian/media/vs_film_copy.h by itself (tests/h264.sh): slopes and plain
// planes of every size keep their values, and nothing is read or written outside.
#include <cstdio>
#include <cstdlib>
#include <vector>

#include "../engine/venetium_symbian/media/vs_film_copy.h"

using venetium::FilmCopy;

int main() {
  static FilmCopy copy;
  int wrong = 0, tried = 0;
  for (int w : {16, 176, 213, 256, 426, 640, 641, 656, 658, 720, 848, 853, 854, 864, 900, 902, 1024, 1280, 1920})
    for (int h : {16, 144, 239, 240, 360, 361, 478, 480, 544, 720}) {
      const FilmCopy::Less less = FilmCopy::LessFor(w);
      const int tw = FilmCopy::Size(w, less), th = FilmCopy::Size(h, less);
      if (tw > 960 || (tw & 1 && less != FilmCopy::kWhole)) { printf("%d is %d wide\n", w, tw); wrong++; }
      for (int off : {0, 5}) {
        // (Just as large as it is, so that the address sanitizer sees a step beside it; the
        // 32 bytes before are the decoder's own.)
        std::vector<uint8_t> memory(32 + 32 + size_t(w) * h);
        uint8_t* from = memory.data() + (32 - reinterpret_cast<uintptr_t>(memory.data()) % 32) + off;
        memory.resize(from - memory.data() + size_t(w) * h);
        from = memory.data() + (from - memory.data());
        const int ts = (tw + 31) & ~31;
        std::vector<uint8_t> to(size_t(ts) * th - (ts - tw));
        auto value = [&](double x, double y) { return x * 200 / w + y * 50 / h; };
        for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) from[y * w + x] = uint8_t(value(x + .5, y + .5));
        copy.Plane(from, w, w, h, to.data(), ts, tw, th, less);
        tried++;
        int worst = 0;
        for (int y = 0; y < th; y++) for (int x = 0; x < tw; x++) {
          const double want = value((x + .5) * w / tw, (y + .5) * h / th);
          const int off_by = abs(int(to[y * ts + x]) - int(want));
          if (off_by > worst) worst = off_by;
        }
        const int most = 3 + 200 * 2 / w + 50 * 2 / h;
        if (worst > most) { printf("%dx%d+%d -> %dx%d: off by %d\n", w, h, off, tw, th, worst); wrong++; }
      }
    }
  printf(wrong ? "copies: WRONG (%d)\n" : "copies: right (%d)\n", wrong ? wrong : tried);
  return wrong != 0;
}
