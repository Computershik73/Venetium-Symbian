// Copyright 2026 The Venetium-symbian Authors. GPL-3.0 (see LICENSE).
//
// The graphics chip for what a frame mostly is: tiles and plain rectangles. Every
// tile goes into a texture once; from then on a page that scrolls is a few
// rectangles for the chip, 3 ms for all of a phone's screen, and nothing to copy.
// viz::SoftwareRenderer draws with this what it can (a frame with a filter or a
// rounded corner it draws as before, and Upload() brings it here).
//
// The frame is a texture, which the program around the engine shows: on Symbian a
// window belongs to the thread that made it. All of this is viz' thread's.
#ifndef VENETIUM_SYMBIAN_SHELL_VS_SCREEN_H_
#define VENETIUM_SYMBIAN_SHELL_VS_SCREEN_H_

#include <stdint.h>

#include <map>
#include <memory>
#include <vector>

#include "third_party/skia/include/core/SkColor.h"
#include "third_party/skia/include/core/SkPixmap.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/rect_f.h"
#include "ui/gfx/geometry/size.h"
#include "ui/gfx/geometry/transform.h"
#include "venetium_symbian/shell/vs_app.h"

namespace venetium {

class Screen {
 public:
  // Null where the phone has no such chip, or this is a PC.
  static std::unique_ptr<Screen> Create();
  // Whether there is one, whose frames the program shows.
  static bool IsUsed();
  // The pixels known by |key| are gone or others now.
  static void Forget(uint64_t key);

  Screen(const Screen&) = delete;
  Screen& operator=(const Screen&) = delete;
  ~Screen();

  // A frame begins: once the last one has been shown. What it does not draw
  // stays as it was.
  void Begin(const gfx::Size& size);
  void SetScissor(const gfx::Rect* rect);
  void Clear(SkColor4f color);
  void DrawRect(const gfx::Transform& transform, const gfx::RectF& rect, SkColor4f color, bool blend);
  // |pixels| are looked at only when |key| is not known yet.
  void DrawPixels(const gfx::Transform& transform, const gfx::RectF& rect, uint64_t key,
                  const SkPixmap& pixels, const gfx::RectF& part, float opacity, bool blend, bool smooth);
  // A frame the processor drew: |damage| of it is new.
  void Upload(const SkPixmap& frame, const gfx::Rect& damage);
  void ReadBack(const SkPixmap& frame);
  void End(const gfx::Rect& damage);

 private:
  struct Texture {
    unsigned id = 0;
    gfx::Size size;
    unsigned used = 0;  // in which frame
    bool smooth = false;
  };
  Screen(const VsGl& gl);
  bool Start();
  unsigned MakeProgram(const char* fragment);
  void Use(unsigned program);
  Texture Take(const gfx::Size& size);
  void Fill(const Texture& texture, const SkPixmap& pixels, const gfx::Rect& part);
  Texture* Find(uint64_t key, const SkPixmap& pixels);
  bool MakeRoom();
  void Quad(const gfx::Transform& transform, const gfx::RectF& rect, const gfx::RectF& uv);
  void DoForget(uint64_t key);

  const VsGl gl_;
  gfx::Size size_;
  unsigned target_ = 0, buffer_ = 0;
  unsigned copy_ = 0, plain_ = 0, program_ = 0;
  int copy_scale_ = -1, copy_opacity_ = -1, plain_scale_ = -1, plain_color_ = -1;
  std::map<uint64_t, Texture> textures_;
  std::vector<Texture> free_;
  Texture frame_;  // for Upload()
  std::vector<uint32_t> rows_;
  unsigned frame_number_ = 0;
  bool blend_ = false;
};

}  // namespace venetium

#endif  // VENETIUM_SYMBIAN_SHELL_VS_SCREEN_H_
