// Copyright 2026 The Venetium-symbian Authors. GPL-3.0 (see LICENSE).

#include "venetium_symbian/shell/vs_screen.h"

#include <string.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <string>
#include <utility>

#include "base/compiler_specific.h"
#include "base/functional/bind.h"
#include "base/logging.h"
#include "base/memory/scoped_refptr.h"
#include "base/no_destructor.h"
#include "base/strings/string_number_conversions.h"
#include "base/synchronization/waitable_event.h"
#include "base/task/single_thread_task_runner.h"
#include "base/threading/platform_thread.h"
#include "base/time/time.h"
#include "ui/gfx/geometry/point_f.h"
#include "venetium_symbian/shell/vs_film_pixels.h"

extern "C" long vs_syscall(long n, long a, long b, long c, long d, long e, long f);

namespace venetium {

namespace {

// (OpenGL ES 2's numbers; its headers here are ANGLE's.)
constexpr unsigned kTexture2D = 0x0DE1, kRgba = 0x1908, kByte = 0x1401, kFloat = 0x1406, kStrip = 5,
                   kFramebuffer = 0x8D40, kColor0 = 0x8CE0, kComplete = 0x8CD5, kColorBit = 0x4000, kBlend = 0x0BE2,
                   kScissorTest = 0x0C11, kOne = 1, kOneMinusAlpha = 0x0303, kMin = 0x2801, kMag = 0x2800,
                   kWrapS = 0x2802, kWrapT = 0x2803, kClamp = 0x812F, kNearest = 0x2600, kLinear = 0x2601,
                   kFragment = 0x8B30, kVertex = 0x8B31, kLinked = 0x8B82, kLuminance = 0x1909, kTexture0 = 0x84C0;

// An E7 had room for 82 tiles of 256 KB; the program's own surfaces want some too.
constexpr size_t kMostFree = 6;

Screen* g_screen = nullptr;
// The thread that draws.
scoped_refptr<base::SingleThreadTaskRunner>& Drawing() {
  static base::NoDestructor<scoped_refptr<base::SingleThreadTaskRunner>> runner;
  return *runner;
}

int BytesPerRow(const SkPixmap& pixels) {
  return static_cast<int>(pixels.rowBytes());
}

}  // namespace

bool FilmToChip(FilmPicture& picture);

// static
std::unique_ptr<Screen> Screen::Create() {
  VsGl gl = {};
  if (vs_syscall(VS_APP_gl, reinterpret_cast<long>(&gl), 0, 0, 0, 0, 0) != 0 || !gl.DrawArrays) {
    return nullptr;
  }
  std::unique_ptr<Screen> screen(new Screen(gl));
  if (!screen->Start()) {
    LOG(ERROR) << "screen: the graphics chip does not do";
    return nullptr;
  }
  g_screen = screen.get();
  Drawing() = base::SingleThreadTaskRunner::GetCurrentDefault();
  g_with_room = &Screen::WithRoom;
  return screen;
}

// static
bool Screen::IsUsed() {
  return g_screen != nullptr;
}

// static
void Screen::Forget(uint64_t key) {
  if (g_screen) {
    g_screen->DoForget(key);
  }
}

Screen::Screen(const VsGl& gl) : gl_(gl) {}

Screen::~Screen() {
  g_screen = nullptr;
}

bool Screen::MakeProgram(Program* both, const char* uniforms, const char* color) {
  // The first row of a frame is the first of its texture: y goes down.
  static const char kVertexText[] =
      "attribute vec2 p; attribute vec2 t; uniform vec2 k; varying vec2 v; varying vec2 q;"
      "void main() { gl_Position = vec4(p * k - 1.0, 0.0, 1.0); v = t; q = p; }";
  // How much of a pixel lies within the corners: |box|: its middle and half its size;
  // |radii|: left top, right top, right bottom, left bottom.
  static const char kPrecision[] =
      "\n#ifdef GL_FRAGMENT_PRECISION_HIGH\nprecision highp float;\n#else\nprecision mediump float;\n#endif\n"
      "varying vec2 v; varying vec2 q;";
  static const char kRound[] =
      "uniform vec4 box; uniform vec4 radii; float seen() { vec2 d = q - box.xy;"
      "float a = d.x < 0.0 ? (d.y < 0.0 ? radii.x : radii.w) : (d.y < 0.0 ? radii.y : radii.z);"
      "vec2 e = abs(d) - box.zw + a; return clamp(0.5 + a - length(max(e, 0.0)) - min(max(e.x, e.y), 0.0), 0.0, 1.0); }";
  for (int round = 0; round < 2; ++round) {
    const std::string fragment = std::string(kPrecision) + uniforms + (round ? kRound : "") + "void main() { gl_FragColor = " + color +
                                 (round ? " * seen()" : "") + "; }";
    const char* const texts[] = {kVertexText, fragment.c_str()};
    const unsigned kinds[] = {kVertex, kFragment};
    Program& program = UNSAFE_TODO(both[round]);
    program.id = gl_.CreateProgram();
    for (int i = 0; i < 2; ++i) {
      const unsigned shader = UNSAFE_TODO(gl_.CreateShader(kinds[i]));
      UNSAFE_TODO(gl_.ShaderSource(shader, 1, &texts[i], nullptr));
      gl_.CompileShader(shader);
      gl_.AttachShader(program.id, shader);
    }
    gl_.BindAttribLocation(program.id, 0, "p");
    gl_.BindAttribLocation(program.id, 1, "t");
    gl_.LinkProgram(program.id);
    int good = 0;
    gl_.GetProgramiv(program.id, kLinked, &good);
    if (!good) {
      LOG(ERROR) << "screen: a program for the chip is wrong: " << color << (round ? ", with corners" : "");
      program.id = 0;
      return false;
    }
    program.scale = gl_.GetUniformLocation(program.id, "k");
    program.opacity = gl_.GetUniformLocation(program.id, "o");
    program.color = gl_.GetUniformLocation(program.id, "f");
    program.light = gl_.GetUniformLocation(program.id, "l");
    program.colors = gl_.GetUniformLocation(program.id, "c");
    program.more = gl_.GetUniformLocation(program.id, "m");
    program.box = gl_.GetUniformLocation(program.id, "box");
    program.radii = gl_.GetUniformLocation(program.id, "radii");
  }
  return true;
}

bool Screen::Start() {
  // (Skia's pixels are blue first, the chip has them red first.)
  if (!MakeProgram(copy_, "uniform sampler2D s; uniform float o;", "texture2D(s, v).bgra * o") ||
      !MakeProgram(plain_, "uniform vec4 f;", "f") ||
      !MakeProgram(own_, "uniform sampler2D s; uniform float o;", "texture2D(s, v) * o")) {
    return false;
  }
  // (|l|: what is dark and how much light a step is; |c|: what the colors add; |m|: how much
  // narrower than half the light's the colors' textures are.)
  if (gl_.ActiveTexture &&
      MakeProgram(film_,
                  "uniform sampler2D s, u, w; uniform float o, m; uniform vec2 l; uniform vec4 c;"
                  "vec4 film() { vec2 t = vec2(v.x * m, v.y);"
                  "float y = (texture2D(s, v).r - l.x) * l.y, b = texture2D(u, t).r - 0.502, r = texture2D(w, t).r - 0.502;"
                  "return vec4(clamp(vec3(y + c.x * r, y - c.y * b - c.z * r, y + c.w * b), 0.0, 1.0), 1.0) * o; }",
                  "film()")) {
    for (Program& program : film_) {
      Use(program);
      gl_.Uniform1i(gl_.GetUniformLocation(program.id, "s"), 0);
      gl_.Uniform1i(gl_.GetUniformLocation(program.id, "u"), 1);
      gl_.Uniform1i(gl_.GetUniformLocation(program.id, "w"), 2);
    }
    g_film_planes = true;
    g_film_to_chip = &FilmToChip;
  } else {
    film_[0].id = film_[1].id = 0;
  }
  gl_.EnableVertexAttribArray(0);
  gl_.EnableVertexAttribArray(1);
  gl_.BlendFunc(kOne, kOneMinusAlpha);
  gl_.GenFramebuffers(1, &buffer_);
  gl_.GenFramebuffers(1, &own_buffer_);
  return gl_.GetError() == 0;
}

void Screen::Use(Program& program) {
  if (program_ != program.id) {
    program_ = program.id;
    gl_.UseProgram(program.id);
  }
  if (program.scaled != into_ && !into_.IsEmpty()) {
    program.scaled = into_;
    gl_.Uniform2f(program.scale, 2.f / into_.width(), 2.f / into_.height());
  }
}

void Screen::Target(unsigned buffer, const gfx::Size& size) {
  gl_.BindFramebuffer(kFramebuffer, buffer);
  gl_.Viewport(0, 0, size.width(), size.height());
  into_ = size;
  round_.reset();
}

bool Screen::HasOwn(uint64_t key) const {
  const auto known = textures_.find(key);
  return known != textures_.end() && known->second.own;
}

bool Screen::BeginOwn(uint64_t key, const gfx::Size& size, const SkPixmap* before) {
  auto known = textures_.find(key);
  const bool fresh = known == textures_.end() || !known->second.own || known->second.size != size;
  if (fresh) {
    if (known != textures_.end()) {
      DoForget(key);
    }
    Texture texture = Take(size);
    if (!texture.id) {
      return false;
    }
    texture.own = true;
    known = textures_.insert_or_assign(key, texture).first;
  }
  known->second.used = frame_number_;
  gl_.BindFramebuffer(kFramebuffer, own_buffer_);
  gl_.FramebufferTexture2D(kFramebuffer, kColor0, kTexture2D, known->second.id, 0);
  Target(own_buffer_, size);
  SetScissor(nullptr);
  if (fresh) {
    Clear(SkColors::kTransparent);
    if (before) {
      const Texture theirs = Take(size);
      if (theirs.id) {
        Fill(theirs, *before, gfx::Rect(size));
        Use(copy_[0]);
        gl_.Uniform1f(copy_[0].opacity, 1);
        Blend(false);
        Quad(gfx::Transform(), gfx::RectF(gfx::SizeF(size)), gfx::RectF(0, 0, 1, 1));
        gl_.DeleteTextures(1, &theirs.id);
      }
    }
  }
  return true;
}

void Screen::DrawOwn(const gfx::Transform& transform, const gfx::RectF& rect, uint64_t key, const gfx::RectF& part, float opacity,
                     bool smooth) {
  const auto known = textures_.find(key);
  if (known == textures_.end()) {
    return;
  }
  Texture& texture = known->second;
  texture.used = frame_number_;
  gl_.BindTexture(kTexture2D, texture.id);
  if (smooth != texture.smooth) {
    texture.smooth = smooth;
    gl_.TexParameteri(kTexture2D, kMin, smooth ? kLinear : kNearest);
    gl_.TexParameteri(kTexture2D, kMag, smooth ? kLinear : kNearest);
  }
  bool blend = true;
  const Program& program = Choose(own_, transform, rect, &blend);
  gl_.Uniform1f(program.opacity, opacity);
  Blend(blend);
  gfx::RectF uv = part;
  uv.InvScale(texture.size.width(), texture.size.height());
  Quad(transform, rect, uv);
}

void Screen::TakeOwn(uint64_t key, const SkPixmap& to) {
  const auto known = textures_.find(key);
  if (known == textures_.end() || !known->second.own) {
    return;
  }
  gl_.BindFramebuffer(kFramebuffer, own_buffer_);
  gl_.FramebufferTexture2D(kFramebuffer, kColor0, kTexture2D, known->second.id, 0);
  Read(known->second.size, to);
  gl_.BindFramebuffer(kFramebuffer, buffer_);
  DoForget(key);
}

void Screen::Blend(bool blend) {
  if (blend != blend_) {
    blend_ = blend;
    blend ? gl_.Enable(kBlend) : gl_.Disable(kBlend);
  }
}

void Screen::SetRound(const gfx::RRectF* round) {
  round_ = round ? std::optional<gfx::RRectF>(*round) : std::nullopt;
}

const Screen::Program& Screen::Choose(Program* both, const gfx::Transform& transform, const gfx::RectF& rect, bool* blend) {
  Program& plain = UNSAFE_TODO(both[0]);
  if (!round_) {
    Use(plain);
    return plain;
  }
  // (Most of what lies in a round box does not touch its corners.)
  using Corner = gfx::RRectF::Corner;
  const gfx::RectF box = round_->rect(), quad = transform.MapRect(rect);
  const float radii[] = {round_->GetCornerRadii(Corner::kUpperLeft).x(), round_->GetCornerRadii(Corner::kUpperRight).x(),
                         round_->GetCornerRadii(Corner::kLowerRight).x(), round_->GetCornerRadii(Corner::kLowerLeft).x()};
  bool touches = false;
  for (int i = 0; i < 4; ++i) {
    const float a = UNSAFE_TODO(radii[i]);
    touches |= a > 0 && quad.Intersects(gfx::RectF(i == 1 || i == 2 ? box.right() - a : box.x(), i >= 2 ? box.bottom() - a : box.y(), a, a));
  }
  if (!touches) {
    Use(plain);
    return plain;
  }
  Program& round = UNSAFE_TODO(both[1]);
  Use(round);
  gl_.Uniform4f(round.box, box.CenterPoint().x(), box.CenterPoint().y(), box.width() / 2, box.height() / 2);
  gl_.Uniform4f(round.radii, radii[0], radii[1], radii[2], radii[3]);
  *blend = true;
  return round;
}

Screen::Texture Screen::Take(const gfx::Size& size) {
  for (size_t i = 0; i < free_.size(); ++i) {
    if (free_[i].size == size) {
      Texture texture = free_[i];
      free_.erase(free_.begin() + i);
      return texture;
    }
  }
  Texture texture;
  texture.size = size;
  gl_.GenTextures(1, &texture.id);
  gl_.BindTexture(kTexture2D, texture.id);
  gl_.TexParameteri(kTexture2D, kMin, kNearest);
  gl_.TexParameteri(kTexture2D, kMag, kNearest);
  gl_.TexParameteri(kTexture2D, kWrapS, kClamp);
  gl_.TexParameteri(kTexture2D, kWrapT, kClamp);
  do {
    gl_.GetError();
    gl_.TexImage2D(kTexture2D, 0, kRgba, size.width(), size.height(), 0, kRgba, kByte, nullptr);
    if (gl_.GetError() == 0) {
      return texture;
    }
  } while (MakeRoom());
  LOG(ERROR) << "screen: no room for a texture of " << size.ToString() << " beside " << textures_.size();
  gl_.DeleteTextures(1, &texture.id);
  return Texture();
}

// All that can be had again: it comes back when it is drawn. (Not the frame that is
// on the screen.)
void Screen::DropAll() {
  std::erase_if(textures_, [this](const auto& one) {
    if (!one.second.own) {
      gl_.DeleteTextures(1, &one.second.id);
    }
    return !one.second.own;
  });
  for (const Texture& texture : free_) {
    gl_.DeleteTextures(1, &texture.id);
  }
  free_.clear();
  if (frame_.id) {
    gl_.DeleteTextures(1, &frame_.id);
    frame_ = Texture();
  }
  for (Film& film : films_) {
    if (film.ids[0]) {
      gl_.DeleteTextures(3, film.ids.data());
    }
    film = Film();
  }
  gl_.Finish();
}

// static
void Screen::WithRoom(void (*open)(void*), void* what) {
  // (Both of them live until the last of the two threads is done with them.)
  struct Turn : base::RefCountedThreadSafe<Turn> {
    base::WaitableEvent gone, done;
  };
  auto turn = base::MakeRefCounted<Turn>();
  Drawing()->PostTask(FROM_HERE, base::BindOnce([](scoped_refptr<Turn> turn) {
                        if (g_screen) {
                          g_screen->DropAll();
                        }
                        turn->gone.Signal();
                        turn->done.TimedWait(base::Seconds(6));
                      }, turn));
  turn->gone.TimedWait(base::Seconds(6));
  open(what);
  turn->done.Signal();
}

// What is not drawn now comes again when it is.
bool Screen::MakeRoom() {
  if (!free_.empty()) {
    for (const Texture& texture : free_) {
      gl_.DeleteTextures(1, &texture.id);
    }
    free_.clear();
    return true;
  }
  auto oldest = textures_.end();
  for (auto it = textures_.begin(); it != textures_.end(); ++it) {
    if (!it->second.own && it->second.used != frame_number_ && (oldest == textures_.end() || it->second.used < oldest->second.used)) {
      oldest = it;
    }
  }
  if (oldest == textures_.end()) {
    return false;
  }
  gl_.DeleteTextures(1, &oldest->second.id);
  textures_.erase(oldest);
  return true;
}

void Screen::Fill(const Texture& texture, const SkPixmap& pixels, const gfx::Rect& part) {
  gl_.BindTexture(kTexture2D, texture.id);
  const void* from = pixels.addr32(0, part.y());
  const int width = texture.size.width();
  if (BytesPerRow(pixels) != width * 4) {
    rows_.resize(static_cast<size_t>(width) * part.height());
    for (int y = 0; y < part.height(); ++y) {
      UNSAFE_TODO(memcpy(rows_.data() + y * width, pixels.addr32(0, part.y() + y), std::min(width, pixels.width()) * 4));
    }
    from = rows_.data();
  }
  gl_.TexSubImage2D(kTexture2D, 0, 0, part.y(), width, part.height(), kRgba, kByte, from);
}

Screen::Texture* Screen::Find(uint64_t key, const SkPixmap& pixels) {
  const auto known = textures_.find(key);
  if (known != textures_.end()) {
    return &known->second;
  }
  if (!pixels.addr() || pixels.colorType() != kN32_SkColorType) {
    return nullptr;
  }
  Texture texture = Take(gfx::Size(pixels.width(), pixels.height()));
  if (!texture.id) {
    return nullptr;
  }
  Fill(texture, pixels, gfx::Rect(texture.size));
  return &(textures_[key] = texture);
}

void Screen::DoForget(uint64_t key) {
  for (Film& film : films_) {
    if (film.key == key) {
      film.key = 0;
    }
  }
  const auto known = textures_.find(key);
  if (known == textures_.end()) {
    return;
  }
  if (free_.size() < kMostFree) {
    known->second.own = false;
    free_.push_back(known->second);
  } else {
    gl_.DeleteTextures(1, &known->second.id);
  }
  textures_.erase(known);
}

void Screen::Begin(const gfx::Size& size) {
  // (A program that shows nothing for so long is in the background.)
  vs_syscall(VS_APP_shown, 200, 0, 0, 0, 0, 0);
  ++frame_number_;
  {
    // (What films that are over had.)
    base::AutoLock hold(FilmPicture::DeadLock());
    if (std::vector<unsigned>& dead = FilmPicture::Dead(); !dead.empty()) {
      gl_.DeleteTextures(static_cast<int>(dead.size()), dead.data());
      dead.clear();
    }
  }
  if (size != size_ || !target_) {
    if (target_) {
      gl_.DeleteTextures(1, &target_);
    }
    if (frame_.id) {
      gl_.DeleteTextures(1, &frame_.id);
      frame_ = Texture();
    }
    size_ = size;
    target_ = Take(size).id;
    gl_.BindFramebuffer(kFramebuffer, buffer_);
    gl_.FramebufferTexture2D(kFramebuffer, kColor0, kTexture2D, target_, 0);
    const unsigned state = gl_.CheckFramebufferStatus(kFramebuffer);
    LOG_IF(ERROR, state != kComplete) << "screen: a frame of " << size.ToString() << " cannot be drawn: " << state;
  }
  Target(buffer_, size);
  SetScissor(nullptr);
}

void Screen::SetScissor(const gfx::Rect* rect) {
  if (!rect) {
    gl_.Disable(kScissorTest);
    return;
  }
  gl_.Enable(kScissorTest);
  gl_.Scissor(rect->x(), rect->y(), rect->width(), rect->height());
}

void Screen::Clear(SkColor4f color) {
  gl_.ClearColor(color.fR * color.fA, color.fG * color.fA, color.fB * color.fA, color.fA);
  gl_.Clear(kColorBit);
}

void Screen::Quad(const gfx::Transform& transform, const gfx::RectF& rect, const gfx::RectF& uv) {
  const gfx::PointF corners[] = {rect.origin(), rect.top_right(), rect.bottom_left(), rect.bottom_right()};
  float v[16];
  for (int i = 0; i < 4; ++i) {
    const gfx::PointF p = transform.MapPoint(UNSAFE_TODO(corners[i]));
    UNSAFE_TODO(v[i * 4]) = p.x();
    UNSAFE_TODO(v[i * 4 + 1]) = p.y();
    UNSAFE_TODO(v[i * 4 + 2]) = i & 1 ? uv.right() : uv.x();
    UNSAFE_TODO(v[i * 4 + 3]) = i & 2 ? uv.bottom() : uv.y();
  }
  const gfx::RectF covers = transform.MapRect(rect);
  const gfx::RectF inside = gfx::IntersectRects(covers, gfx::RectF(gfx::SizeF(into_)));
  drawn_pixels_ += static_cast<int>(inside.width() * inside.height());
  if (telling_) {
    told_ += (told_.empty() ? "" : "; ") + base::NumberToString(into_.width()) + "x" + base::NumberToString(into_.height()) + ": " +
             covers.ToString() + (blend_ ? " blended" : "") + (round_ ? " round" : "");
  }
  gl_.VertexAttribPointer(0, 2, kFloat, 0, 16, v);
  gl_.VertexAttribPointer(1, 2, kFloat, 0, 16, UNSAFE_TODO(v + 2));
  gl_.DrawArrays(kStrip, 0, 4);
}

void Screen::DrawRect(const gfx::Transform& transform, const gfx::RectF& rect, SkColor4f color, bool blend) {
  const Program& program = Choose(plain_, transform, rect, &blend);
  gl_.Uniform4f(program.color, color.fR * color.fA, color.fG * color.fA, color.fB * color.fA, color.fA);
  Blend(blend);
  Quad(transform, rect, gfx::RectF());
}

void Screen::DrawPixels(const gfx::Transform& transform, const gfx::RectF& rect, uint64_t key, const SkPixmap& pixels,
                        const gfx::RectF& part, float opacity, bool blend, bool smooth) {
  if (film_[0].id && AsFilm(pixels)) {
    DrawFilm(transform, rect, key, pixels, part, opacity, blend);
    return;
  }
  Texture* texture = Find(key, pixels);
  if (!texture) {
    return;
  }
  texture->used = frame_number_;
  gl_.BindTexture(kTexture2D, texture->id);
  if (smooth != texture->smooth) {
    texture->smooth = smooth;
    gl_.TexParameteri(kTexture2D, kMin, smooth ? kLinear : kNearest);
    gl_.TexParameteri(kTexture2D, kMag, smooth ? kLinear : kNearest);
  }
  const Program& program = Choose(copy_, transform, rect, &blend);
  gl_.Uniform1f(program.opacity, opacity);
  Blend(blend);
  gfx::RectF uv = part;
  uv.InvScale(texture->size.width(), texture->size.height());
  Quad(transform, rect, uv);
}

namespace {

// Each plane a texture as wide as its rows are long. False: there is no room.
bool FillFilm(const VsGl& gl, const FilmPicture& picture, std::array<unsigned, 3>& ids, std::array<int, 3>& made, int& made_height) {
  const bool same = made == picture.strides && made_height == picture.height;
  for (int i = 2; i >= 0; --i) {
    UNSAFE_TODO({
      const int width = picture.strides[i], height = i ? (picture.height + 1) / 2 : picture.height;
      gl.ActiveTexture(kTexture0 + i);
      if (!ids[i]) {
        gl.GenTextures(1, &ids[i]);
        gl.BindTexture(kTexture2D, ids[i]);
        gl.TexParameteri(kTexture2D, kMin, kLinear);
        gl.TexParameteri(kTexture2D, kMag, kLinear);
        gl.TexParameteri(kTexture2D, kWrapS, kClamp);
        gl.TexParameteri(kTexture2D, kWrapT, kClamp);
      } else {
        gl.BindTexture(kTexture2D, ids[i]);
      }
      if (same) {
        gl.TexSubImage2D(kTexture2D, 0, 0, 0, width, height, kLuminance, kByte, picture.planes[i]);
        continue;
      }
      gl.GetError();
      gl.TexImage2D(kTexture2D, 0, kLuminance, width, height, 0, kLuminance, kByte, picture.planes[i]);
      if (gl.GetError()) {
        gl.DeleteTextures(3, ids.data());
        ids = {};
        made = {};
        return false;
      }
    });
  }
  made = picture.strides;
  made_height = picture.height;
  return true;
}

}  // namespace

// A context of its own for the thread that asks first; others have none.
bool FilmToChip(FilmPicture& picture) {
  static std::atomic<int> owner{0};
  static VsGl gl;
  const int self = static_cast<int>(base::PlatformThread::CurrentId().raw());
  int nobody = 0;
  if (owner.compare_exchange_strong(nobody, self)) {
    if (vs_syscall(VS_APP_gl, reinterpret_cast<long>(&gl), 1, 0, 0, 0, 0) != 0) {
      g_film_to_chip = nullptr;
      return false;
    }
  } else if (nobody != self) {
    return false;
  }
  if (!FillFilm(gl, picture, picture.textures, picture.made, picture.made_height)) {
    return false;
  }
  // (In order: whatever the other context draws from now on has it. To wait until the chip
  // has no more to do, Finish(), was to wait for the page as well: 130 ms at vk.ru.)
  const base::TimeTicks began = base::TimeTicks::Now();
  gl.Flush();
  g_film_times.sent_us += static_cast<int>((base::TimeTicks::Now() - began).InMicroseconds());
  return true;
}

bool Screen::DrawFilm(const gfx::Transform& transform, const gfx::RectF& rect, uint64_t key, const SkPixmap& pixels,
                      const gfx::RectF& part, float opacity, bool blend) {
  const scoped_refptr<FilmPicture> picture = FilmPictures::Get().Find(AsFilm(pixels)->picture);
  if (!picture) {
    return false;
  }
  const base::TimeTicks began = base::TimeTicks::Now();
  const base::ThreadTicks cpu = base::ThreadTicks::Now();
  if (picture->there) {
    UNSAFE_TODO({
      for (int i = 2; i >= 0; --i) {
        gl_.ActiveTexture(kTexture0 + i);
        gl_.BindTexture(kTexture2D, picture->textures[i]);
      }
    });
  } else {
    Film* film = &films_[0];
    for (Film& one : films_) {
      if (one.key == picture->number) {
        film = &one;
        break;
      }
      if (one.used < film->used) {
        film = &one;
      }
    }
    if (film->key != picture->number) {
      while (!FillFilm(gl_, *picture, film->ids, film->made, film->made_height)) {
        if (!MakeRoom()) {
          film->key = 0;
          gl_.ActiveTexture(kTexture0);
          return false;
        }
      }
    }
    UNSAFE_TODO({
      for (int i = 2; i >= 0; --i) {
        gl_.ActiveTexture(kTexture0 + i);
        gl_.BindTexture(kTexture2D, film->ids[i]);
      }
    });
    film->key = picture->number;
    film->used = frame_number_;
  }
  if (picture->number != last_film_) {
    last_film_ = picture->number;
    g_film_times.drawn++;
    g_film_times.drawn_us += static_cast<int>((base::TimeTicks::Now() - began).InMicroseconds());
    g_film_times.drawn_cpu_us += static_cast<int>((base::ThreadTicks::Now() - cpu).InMicroseconds());
  }
  const gfx::Size size(picture->strides[0], picture->height);
  const Program& program = Choose(film_, transform, rect, &blend);
  gl_.Uniform1f(program.opacity, opacity);
  const bool whole = picture->kind & 2, hd = picture->kind & 1;
  gl_.Uniform1f(program.more, picture->strides[0] / 2.f / picture->strides[1]);
  gl_.Uniform2f(program.light, whole ? 0.f : 0.0627f, whole ? 1.f : 1.164f);
  const float more = whole ? 1.f : 1.138f;
  hd ? gl_.Uniform4f(program.colors, 1.575f * more, 0.187f * more, 0.468f * more, 1.856f * more)
     : gl_.Uniform4f(program.colors, 1.402f * more, 0.344f * more, 0.714f * more, 1.772f * more);
  Blend(blend);
  // (|part| is of the picture; the texture is as wide as its rows are long.)
  gfx::RectF uv = part;
  uv.InvScale(size.width(), size.height());
  Quad(transform, rect, uv);
  return true;
}

void Screen::Upload(const SkPixmap& frame, const gfx::Rect& damage) {
  gfx::Rect part = damage;
  part.Intersect(gfx::Rect(size_));
  if (part.IsEmpty()) {
    return;
  }
  if (!frame_.id) {
    frame_ = Take(size_);
  }
  Fill(frame_, frame, gfx::Rect(0, part.y(), size_.width(), part.height()));
  Use(copy_[0]);
  gl_.Uniform1f(copy_[0].opacity, 1);
  Blend(false);
  SetScissor(nullptr);
  gfx::RectF uv(part);
  uv.InvScale(size_.width(), size_.height());
  Quad(gfx::Transform(), gfx::RectF(part), uv);
}

void Screen::ReadBack(const SkPixmap& frame) {
  gl_.BindFramebuffer(kFramebuffer, buffer_);
  Read(size_, frame);
}

void Screen::Read(const gfx::Size& size, const SkPixmap& frame) {
  const int width = std::min(frame.width(), size.width());
  const int height = std::min(frame.height(), size.height());
  rows_.resize(static_cast<size_t>(size.width()) * height);
  gl_.ReadPixels(0, 0, size.width(), height, kRgba, kByte, rows_.data());
  for (int y = 0; y < height; ++y) {
    const uint32_t* from = UNSAFE_TODO(rows_.data() + y * size.width());
    uint32_t* to = frame.writable_addr32(0, y);
    for (int x = 0; x < width; ++x) {
      const uint32_t c = UNSAFE_TODO(from[x]);
      UNSAFE_TODO(to[x]) = (c & 0xff00ff00) | (c & 0xff) << 16 | (c >> 16 & 0xff);
    }
  }
}

void Screen::End(const gfx::Rect& damage) {
  const base::TimeTicks began = base::TimeTicks::Now();
  gl_.Finish();
  g_film_times.frames++;
  g_film_times.chip_us += static_cast<int>((base::TimeTicks::Now() - began).InMicroseconds());
  g_film_times.pixels += std::exchange(drawn_pixels_, 0) / 1000;
  if (telling_) {
    LOG(WARNING) << "vs: a frame: " << told_;
    told_.clear();
  }
  telling_ = g_film_times.tell_frame.exchange(false);
  vs_syscall(VS_APP_present, damage.x(), damage.y(), damage.width(), damage.height(), target_, size_.width() << 16 | size_.height());
}

}  // namespace venetium
