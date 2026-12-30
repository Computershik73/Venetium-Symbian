// Copyright 2026 The Venetium-symbian Authors. GPL-3.0 (see LICENSE).

#include "venetium_symbian/shell/vs_screen.h"

#include <string.h>

#include <algorithm>
#include <utility>

#include "base/compiler_specific.h"
#include "base/logging.h"
#include "ui/gfx/geometry/point_f.h"

extern "C" long vs_syscall(long n, long a, long b, long c, long d, long e, long f);

namespace venetium {

namespace {

// (OpenGL ES 2's numbers; its headers here are ANGLE's.)
constexpr unsigned kTexture2D = 0x0DE1, kRgba = 0x1908, kByte = 0x1401, kFloat = 0x1406, kStrip = 5,
                   kFramebuffer = 0x8D40, kColor0 = 0x8CE0, kComplete = 0x8CD5, kColorBit = 0x4000, kBlend = 0x0BE2,
                   kScissorTest = 0x0C11, kOne = 1, kOneMinusAlpha = 0x0303, kMin = 0x2801, kMag = 0x2800,
                   kWrapS = 0x2802, kWrapT = 0x2803, kClamp = 0x812F, kNearest = 0x2600, kLinear = 0x2601,
                   kFragment = 0x8B30, kVertex = 0x8B31, kLinked = 0x8B82;

// An E7 had room for 82 tiles of 256 KB; the program's own surfaces want some too.
constexpr size_t kMostFree = 6;

Screen* g_screen = nullptr;

int BytesPerRow(const SkPixmap& pixels) {
  return static_cast<int>(pixels.rowBytes());
}

}  // namespace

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

unsigned Screen::MakeProgram(const char* fragment) {
  // The first row of a frame is the first of its texture: y goes down.
  static const char kVertexText[] =
      "attribute vec2 p; attribute vec2 t; uniform vec2 k; varying mediump vec2 v;"
      "void main() { gl_Position = vec4(p * k - 1.0, 0.0, 1.0); v = t; }";
  const unsigned program = gl_.CreateProgram();
  const char* const texts[] = {kVertexText, fragment};
  const unsigned kinds[] = {kVertex, kFragment};
  for (int i = 0; i < 2; ++i) {
    const unsigned shader = UNSAFE_TODO(gl_.CreateShader(kinds[i]));
    UNSAFE_TODO(gl_.ShaderSource(shader, 1, &texts[i], nullptr));
    gl_.CompileShader(shader);
    gl_.AttachShader(program, shader);
  }
  gl_.BindAttribLocation(program, 0, "p");
  gl_.BindAttribLocation(program, 1, "t");
  gl_.LinkProgram(program);
  int good = 0;
  gl_.GetProgramiv(program, kLinked, &good);
  return good ? program : 0;
}

bool Screen::Start() {
  // (Skia's pixels are blue first, the chip has them red first.)
  copy_ = MakeProgram(
      "precision mediump float; uniform sampler2D s; uniform float o; varying mediump vec2 v;"
      "void main() { gl_FragColor = texture2D(s, v).bgra * o; }");
  plain_ = MakeProgram("precision mediump float; uniform vec4 c; void main() { gl_FragColor = c; }");
  if (!copy_ || !plain_) {
    return false;
  }
  copy_scale_ = gl_.GetUniformLocation(copy_, "k");
  copy_opacity_ = gl_.GetUniformLocation(copy_, "o");
  plain_scale_ = gl_.GetUniformLocation(plain_, "k");
  plain_color_ = gl_.GetUniformLocation(plain_, "c");
  gl_.EnableVertexAttribArray(0);
  gl_.EnableVertexAttribArray(1);
  gl_.BlendFunc(kOne, kOneMinusAlpha);
  gl_.GenFramebuffers(1, &buffer_);
  return gl_.GetError() == 0;
}

void Screen::Use(unsigned program) {
  if (program_ != program) {
    program_ = program;
    gl_.UseProgram(program);
  }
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
    if (it->second.used != frame_number_ && (oldest == textures_.end() || it->second.used < oldest->second.used)) {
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
  const auto known = textures_.find(key);
  if (known == textures_.end()) {
    return;
  }
  if (free_.size() < kMostFree) {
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
    gl_.Viewport(0, 0, size.width(), size.height());
    Use(copy_);
    gl_.Uniform2f(copy_scale_, 2.f / size.width(), 2.f / size.height());
    Use(plain_);
    gl_.Uniform2f(plain_scale_, 2.f / size.width(), 2.f / size.height());
  }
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
  gl_.VertexAttribPointer(0, 2, kFloat, 0, 16, v);
  gl_.VertexAttribPointer(1, 2, kFloat, 0, 16, UNSAFE_TODO(v + 2));
  gl_.DrawArrays(kStrip, 0, 4);
}

void Screen::DrawRect(const gfx::Transform& transform, const gfx::RectF& rect, SkColor4f color, bool blend) {
  Use(plain_);
  gl_.Uniform4f(plain_color_, color.fR * color.fA, color.fG * color.fA, color.fB * color.fA, color.fA);
  if (blend != blend_) {
    blend_ = blend;
    blend ? gl_.Enable(kBlend) : gl_.Disable(kBlend);
  }
  Quad(transform, rect, gfx::RectF());
}

void Screen::DrawPixels(const gfx::Transform& transform, const gfx::RectF& rect, uint64_t key, const SkPixmap& pixels,
                        const gfx::RectF& part, float opacity, bool blend, bool smooth) {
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
  Use(copy_);
  gl_.Uniform1f(copy_opacity_, opacity);
  if (blend != blend_) {
    blend_ = blend;
    blend ? gl_.Enable(kBlend) : gl_.Disable(kBlend);
  }
  gfx::RectF uv = part;
  uv.InvScale(texture->size.width(), texture->size.height());
  Quad(transform, rect, uv);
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
  Use(copy_);
  gl_.Uniform1f(copy_opacity_, 1);
  if (blend_) {
    blend_ = false;
    gl_.Disable(kBlend);
  }
  SetScissor(nullptr);
  gfx::RectF uv(part);
  uv.InvScale(size_.width(), size_.height());
  Quad(gfx::Transform(), gfx::RectF(part), uv);
}

void Screen::ReadBack(const SkPixmap& frame) {
  const int width = std::min(frame.width(), size_.width());
  const int height = std::min(frame.height(), size_.height());
  rows_.resize(static_cast<size_t>(size_.width()) * height);
  gl_.ReadPixels(0, 0, size_.width(), height, kRgba, kByte, rows_.data());
  for (int y = 0; y < height; ++y) {
    const uint32_t* from = UNSAFE_TODO(rows_.data() + y * size_.width());
    uint32_t* to = frame.writable_addr32(0, y);
    for (int x = 0; x < width; ++x) {
      const uint32_t c = UNSAFE_TODO(from[x]);
      UNSAFE_TODO(to[x]) = (c & 0xff00ff00) | (c & 0xff) << 16 | (c >> 16 & 0xff);
    }
  }
}

void Screen::End(const gfx::Rect& damage) {
  gl_.Finish();
  vs_syscall(VS_APP_present, damage.x(), damage.y(), damage.width(), damage.height(), target_, size_.width() << 16 | size_.height());
}

}  // namespace venetium
