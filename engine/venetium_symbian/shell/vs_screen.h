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

#include <array>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "third_party/skia/include/core/SkColor.h"
#include "third_party/skia/include/core/SkPixmap.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/rect_f.h"
#include "ui/gfx/geometry/rrect_f.h"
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
  // What is drawn next is seen only within |round| (null: all of it).
  void SetRound(const gfx::RRectF* round);
  void Clear(SkColor4f color);
  void DrawRect(const gfx::Transform& transform, const gfx::RectF& rect, SkColor4f color, bool blend);
  // |pixels| are looked at only when |key| is not known yet.
  void DrawPixels(const gfx::Transform& transform, const gfx::RectF& rect, uint64_t key,
                  const SkPixmap& pixels, const gfx::RectF& part, float opacity, bool blend, bool smooth);
  // A picture within the frame that is drawn by itself first, known by |key|, and then as
  // a part of others: what is drawn next goes into it, until the next of these or Begin().
  // It keeps what it had. |before|: what the processor drew of it, if it did last time.
  // False: there is no room for it.
  bool BeginOwn(uint64_t key, const gfx::Size& size, const SkPixmap* before);
  bool HasOwn(uint64_t key) const;
  void DrawOwn(const gfx::Transform& transform, const gfx::RectF& rect, uint64_t key, const gfx::RectF& part, float opacity,
               bool smooth);
  // The processor goes on with it.
  void TakeOwn(uint64_t key, const SkPixmap& to);
  // A frame the processor drew: |damage| of it is new.
  void Upload(const SkPixmap& frame, const gfx::Rect& damage);
  void ReadBack(const SkPixmap& frame);
  void End(const gfx::Rect& damage);

  // (g_with_room.)
  static void WithRoom(void (*open)(void*), void* what);

 private:
  struct Texture {
    unsigned id = 0;
    gfx::Size size;
    unsigned used = 0;  // in which frame
    bool smooth = false;
    bool own = false;   // drawn here: it cannot be had again
  };
  Screen(const VsGl& gl);
  bool Start();
  // [1]: with corners cut off.
  struct Program {
    unsigned id = 0;
    int scale = -1, opacity = -1, color = -1, light = -1, colors = -1, box = -1, radii = -1, more = -1;
    gfx::Size scaled;  // for a target so large
  };
  bool MakeProgram(Program* both, const char* uniforms, const char* color);
  void Use(Program& program);
  // Draws into |texture|.
  void Target(unsigned buffer, const gfx::Size& size);
  void Read(const gfx::Size& size, const SkPixmap& to);
  // The one of the two for this quad; what is not opaque then is blended.
  const Program& Choose(Program* both, const gfx::Transform& transform, const gfx::RectF& rect, bool* blend);
  void Blend(bool blend);
  Texture Take(const gfx::Size& size);
  void Fill(const Texture& texture, const SkPixmap& pixels, const gfx::Rect& part);
  Texture* Find(uint64_t key, const SkPixmap& pixels);
  bool MakeRoom();
  void DropAll();
  void Quad(const gfx::Transform& transform, const gfx::RectF& rect, const gfx::RectF& uv);
  void DoForget(uint64_t key);
  // A film's planes, each a texture of its own; false: they cannot be.
  bool DrawFilm(const gfx::Transform& transform, const gfx::RectF& rect, uint64_t key, const SkPixmap& pixels,
                const gfx::RectF& part, float opacity, bool blend);

  const VsGl gl_;
  gfx::Size size_;
  unsigned target_ = 0, buffer_ = 0, own_buffer_ = 0;
  gfx::Size into_;  // how large that is which is drawn into
  unsigned program_ = 0;
  Program copy_[2], plain_[2], film_[2], own_[2];
  std::optional<gfx::RRectF> round_;
  struct Film {
    std::array<unsigned, 3> ids = {};
    std::array<int, 3> made = {};  // how wide they are
    int made_height = 0;
    uint64_t key = 0;              // the picture's number
    unsigned used = 0;
  };
  uint64_t last_film_ = 0;
  Film films_[2];  // (one is on its way to the screen while the next is filled)
  std::map<uint64_t, Texture> textures_;
  std::vector<Texture> free_;
  Texture frame_;  // for Upload()
  std::vector<uint32_t> rows_;
  unsigned frame_number_ = 0;
  bool blend_ = false;
  int drawn_pixels_ = 0;    // of this frame, however often each
  bool telling_ = false;    // of what this frame is made
  std::string told_;
};

}  // namespace venetium

#endif  // VENETIUM_SYMBIAN_SHELL_VS_SCREEN_H_
