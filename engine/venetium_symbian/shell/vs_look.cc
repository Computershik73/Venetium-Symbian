// Copyright 2026 The Venetium-symbian Authors. GPL-3.0 (see LICENSE).

#include "venetium_symbian/shell/vs_look.h"

#include <math.h>

#include <algorithm>
#include <map>
#include <tuple>

#include "base/no_destructor.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/utf_string_conversions.h"
#include "third_party/skia/include/core/SkCanvas.h"
#include "third_party/skia/include/core/SkPaint.h"
#include "third_party/skia/include/core/SkPathBuilder.h"
#include "third_party/skia/include/core/SkRRect.h"

namespace venetium {

namespace {

bool g_dark = false;

constexpr Palette kLight = {
    .dark = false,
    .frame = Rgb(0x000000),
    .bar_line = Rgb(0xffffff),
    .bar_top = Rgb(0xe4e4e4),
    .bar_bottom = Rgb(0xcfcfcf),
    .bar_edge = Rgb(0x8a8a8a),
    .field = Rgb(0xfdfdfd),
    .field_bottom = Rgb(0xf7f7f7),
    .field_edge_top = Rgb(0x919191),
    .field_edge = Rgb(0xa7a7a7),
    .icon = Rgb(0x666666),
    .disabled_icon = Rgb(0xb7b7b7),
    .icon_light = 0xbfffffff,
    .field_icon = Rgb(0x848484),
    .lock = Rgb(0x3f9b35),
    .text = Rgb(0x222222),
    .secondary_text = Rgb(0x777777),
    .placeholder = Rgb(0xb0b0b0),
    .accent = Rgb(0x3b82d6),
    .divider = Rgb(0xd4d4d4),
    .page = Rgb(0xffffff),
    .tile_edge = Rgb(0xd9d9d9),
    .tile = Rgb(0xfefefe),
    .tile_bottom = Rgb(0xf4f4f4),
    .page_bar = Rgb(0xf1f1f1),
    .page_bar_edge = Rgb(0xa2a2a2),
    .chosen = Rgb(0xcbddf0),
    .link = Rgb(0x3a78c3),
    .ground = Rgb(0xffffff),
    .menu = Rgb(0xffffff),
    .menu_edge = Rgb(0xa5a5a5),
    .highlight = Rgb(0xd5e3f4),
    .card_line = Rgb(0xf6f6f6),
    .card_top = Rgb(0xe0e0e0),
    .card_bottom = Rgb(0xcacaca),
};

constexpr Palette kDark = {
    .dark = true,
    .frame = Rgb(0x000000),
    .bar_line = Rgb(0x545454),
    .bar_top = Rgb(0x3a3a3a),
    .bar_bottom = Rgb(0x262626),
    .bar_edge = Rgb(0x000000),
    .field = Rgb(0x1c1c1c),
    .field_bottom = Rgb(0x212121),
    .field_edge_top = Rgb(0x0c0c0c),
    .field_edge = Rgb(0x565656),
    .icon = Rgb(0xd2d2d2),
    .disabled_icon = Rgb(0x646464),
    .icon_light = 0x99000000,
    .field_icon = Rgb(0x9c9c9c),
    .lock = Rgb(0x6dbb63),
    .text = Rgb(0xe9e9e9),
    .secondary_text = Rgb(0x9c9c9c),
    .placeholder = Rgb(0x7c7c7c),
    .accent = Rgb(0x6fa8ea),
    .divider = Rgb(0x3c3c3c),
    .page = Rgb(0x141414),
    .tile_edge = Rgb(0x3d3d3d),
    .tile = Rgb(0x262626),
    .tile_bottom = Rgb(0x1d1d1d),
    .page_bar = Rgb(0x202020),
    .page_bar_edge = Rgb(0x000000),
    .chosen = Rgb(0x2c435c),
    .link = Rgb(0x7fb0ea),
    .ground = Rgb(0x000000),
    .menu = Rgb(0x202124),
    .menu_edge = Rgb(0x4a4a4a),
    .highlight = Rgb(0x33465c),
    .card_line = Rgb(0x434343),
    .card_top = Rgb(0x303030),
    .card_bottom = Rgb(0x232323),
};

struct P2 {
  float x, y;
};

// An icon on the grid: strokes of 2 points unless told otherwise, and fills.
class Pen {
 public:
  Pen(SkCanvas* canvas, SkColor color) : canvas_(canvas) {
    fill_.setColor(color);
    fill_.setAntiAlias(true);
    stroke_ = fill_;
    stroke_.setStyle(SkPaint::kStroke_Style);
    stroke_.setStrokeCap(SkPaint::kRound_Cap);
    stroke_.setStrokeJoin(SkPaint::kRound_Join);
  }
  void Stroke(const SkPath& path, float width = 2) {
    stroke_.setStrokeWidth(width);
    canvas_->drawPath(path, stroke_);
  }
  void Fill(const SkPath& path) { canvas_->drawPath(path, fill_); }
  void Line(std::initializer_list<P2> points, float width = 2) { Stroke(Poly(points, false), width); }
  void Shape(std::initializer_list<P2> points) { Fill(Poly(points, true)); }
  void Ring(float x, float y, float r, float width = 2) { Stroke(SkPath::Circle(x, y, r), width); }
  void Disc(float x, float y, float r) { Fill(SkPath::Circle(x, y, r)); }
  void Box(float x, float y, float w, float h, float r = 0) {
    Fill(SkPath::RRect(SkRect::MakeXYWH(x, y, w, h), r, r));
  }

 private:
  static SkPath Poly(std::initializer_list<P2> points, bool close) {
    SkPathBuilder path;
    bool first = true;
    for (const P2& p : points) {
      first ? path.moveTo(p.x, p.y) : path.lineTo(p.x, p.y);
      first = false;
    }
    if (close) {
      path.close();
    }
    return path.detach();
  }
  raw_ptr<SkCanvas> canvas_;
  SkPaint fill_, stroke_;
};

SkRect Around(float x, float y, float r) {
  return SkRect::MakeLTRB(x - r, y - r, x + r, y + r);
}

SkPath Star() {
  SkPathBuilder path;
  for (int i = 0; i < 10; ++i) {
    const float r = i % 2 ? 4 : 10;
    const float a = -M_PI / 2 + i * M_PI / 5;
    const float x = 12 + r * cosf(a), y = 12.8f + r * sinf(a);
    i ? path.lineTo(x, y) : path.moveTo(x, y);
  }
  path.close();
  return path.detach();
}

void DrawOnGrid(Icon icon, Pen& pen) {
  switch (icon) {
    case Icon::kBack:
      pen.Line({{20, 12}, {5, 12}}, 4);
      pen.Line({{11.7f, 4.2f}, {4, 12}, {11.7f, 19.8f}}, 4);
      break;
    case Icon::kForward:
      pen.Line({{4, 12}, {19, 12}}, 4);
      pen.Line({{12.3f, 4.2f}, {20, 12}, {12.3f, 19.8f}}, 4);
      break;
    case Icon::kReload: {
      SkPathBuilder arc;
      arc.addArc(Around(11.6f, 12.2f, 7.6f), 20, 1.72f * 180 - 20);
      pen.Stroke(arc.detach(), 3.8f);
      pen.Shape({{21.8f, 2.2f}, {21.8f, 11}, {13, 11}});
      break;
    }
    case Icon::kClose:
      pen.Line({{5, 5}, {19, 19}}, 3.6f);
      pen.Line({{19, 5}, {5, 19}}, 3.6f);
      break;
    case Icon::kHome:
      pen.Line({{3.5f, 11.5f}, {12, 4}, {20.5f, 11.5f}});
      pen.Line({{6, 9.5f}, {6, 20}, {18, 20}, {18, 9.5f}});
      pen.Line({{10, 20}, {10, 14}, {14, 14}, {14, 20}});
      break;
    case Icon::kPlus:
      pen.Box(10, 3, 4, 18);
      pen.Box(3, 10, 18, 4);
      break;
    case Icon::kMenu:
      for (float y : {4.0f, 10.5f, 17.0f}) {
        pen.Box(4, y, 16, 3, 0.7f);
      }
      break;
    case Icon::kLock: {
      pen.Box(6, 11, 12, 9, 1.5f);
      SkPathBuilder shackle;
      shackle.moveTo(8.5f, 11).lineTo(8.5f, 8.5f);
      shackle.arcTo(Around(12, 8.5f, 3.5f), 180, 180, false);
      shackle.lineTo(15.5f, 11);
      pen.Stroke(shackle.detach());
      break;
    }
    case Icon::kInfo:
      pen.Ring(12, 12, 8.5f);
      pen.Disc(12, 8, 1.3f);
      pen.Line({{12, 11}, {12, 16.5f}});
      break;
    case Icon::kSearch:
      pen.Ring(9.6f, 9.6f, 6.2f, 2.6f);
      pen.Line({{15, 15}, {20, 20}}, 4);
      break;
    case Icon::kStar:
      pen.Stroke(Star(), 1.6f);
      break;
    case Icon::kStarFilled:
      pen.Fill(Star());
      pen.Stroke(Star(), 1.6f);
      break;
    case Icon::kShare:
      pen.Line({{8.5f, 10}, {6, 10}, {6, 20}, {18, 20}, {18, 10}, {15.5f, 10}});
      pen.Line({{12, 3.5f}, {12, 14}});
      pen.Line({{8.5f, 7}, {12, 3.5f}, {15.5f, 7}});
      break;
    case Icon::kUp:
      pen.Line({{6, 15}, {12, 9}, {18, 15}});
      break;
    case Icon::kDown:
      pen.Line({{6, 9}, {12, 15}, {18, 9}});
      break;
    case Icon::kGlobe:
      pen.Ring(12, 12, 9.6f, 1.8f);
      pen.Stroke(SkPath::Oval(SkRect::MakeXYWH(7.6f, 2.4f, 8.8f, 19.2f)), 1.4f);
      pen.Line({{12, 2.4f}, {12, 21.6f}}, 1.4f);
      pen.Line({{2.4f, 12}, {21.6f, 12}}, 1.4f);
      pen.Line({{4.2f, 7}, {19.8f, 7}}, 1.4f);
      pen.Line({{4.2f, 17}, {19.8f, 17}}, 1.4f);
      break;
    case Icon::kClock:
      pen.Ring(12, 12, 8.5f);
      pen.Line({{12, 7}, {12, 12}, {15.5f, 14}});
      break;
    case Icon::kTrash:
      pen.Line({{4, 6.5f}, {20, 6.5f}});
      pen.Line({{9.5f, 6.5f}, {9.5f, 4}, {14.5f, 4}, {14.5f, 6.5f}});
      pen.Line({{6, 6.5f}, {7.2f, 20}, {16.8f, 20}, {18, 6.5f}});
      pen.Line({{10, 10}, {10, 16.5f}});
      pen.Line({{14, 10}, {14, 16.5f}});
      break;
    case Icon::kGrid:
      for (float y : {5.f, 13.f}) {
        for (float x : {1.f, 9.f, 17.f}) {
          pen.Box(x, y, 6.5f, 6.5f);
        }
      }
      break;
    case Icon::kCheck:
      pen.Line({{4.5f, 12.5f}, {10, 18}, {20, 6}}, 3);
      break;
  }
}

// Small pictures that are drawn again and again, each once.
const SkBitmap& Drawn(const std::string& key, const gfx::Size& size, const std::function<void(SkCanvas*)>& draw) {
  static base::NoDestructor<std::map<std::string, SkBitmap>> known;
  auto it = known->find(key);
  if (it != known->end()) {
    return it->second;
  }
  if (known->size() > 80) {
    known->clear();
  }
  SkBitmap bitmap;
  bitmap.allocN32Pixels(size.width(), size.height());
  bitmap.eraseColor(SK_ColorTRANSPARENT);
  SkCanvas canvas(bitmap);
  draw(&canvas);
  bitmap.setImmutable();
  return (*known)[key] = bitmap;
}

gfx::Rect Middle(const gfx::Rect& box, const gfx::Size& size) {
  return gfx::Rect(box.x() + (box.width() - size.width()) / 2, box.y() + (box.height() - size.height()) / 2,
                   size.width(), size.height());
}

}  // namespace

const Palette& Colors() {
  return g_dark ? kDark : kLight;
}

void SetDark(bool dark) {
  g_dark = dark;
}

void DrawIcon(Painter& painter, Icon icon, float points, SkColor color, const gfx::Rect& box, SkColor light) {
  // (With a light line it is as much higher at its top and its bottom, so that
  // the icon stays in the middle.)
  const int size = P(points);
  const int below = SkColorGetA(light) ? 1 : 0;
  const std::string key = base::NumberToString(static_cast<int>(icon)) + " " + base::NumberToString(size) + " " +
                          base::NumberToString(color) + " " + base::NumberToString(light);
  const SkBitmap& image = Drawn(key, gfx::Size(size, size + 2 * below), [&](SkCanvas* canvas) {
    canvas->translate(0, below);
    canvas->scale(size / 24.f, size / 24.f);
    if (below) {
      canvas->save();
      canvas->translate(0, 24.f / size);
      Pen pen(canvas, light);
      DrawOnGrid(icon, pen);
      canvas->restore();
    }
    Pen pen(canvas, color);
    DrawOnGrid(icon, pen);
  });
  painter.Image(image, Middle(box, gfx::Size(image.width(), image.height())));
}

void DrawTabCount(Painter& painter, int count, SkColor color, const gfx::Rect& box, SkColor light) {
  const std::string key = "tabs " + base::NumberToString(std::min(count, 100)) + " " + base::NumberToString(color) + " " +
                          base::NumberToString(light);
  const float scale = PointScale();
  const int size = P(26);
  const SkBitmap& image = Drawn(key, gfx::Size(size, size), [&](SkCanvas* canvas) {
    auto draw = [&](SkColor paint) {
      canvas->save();
      canvas->scale(scale, scale);
      Pen pen(canvas, paint);
      pen.Stroke(SkPath::RRect(SkRect::MakeXYWH(7, 7, 16, 16), 2.5f, 2.5f));
      SkPathBuilder behind;
      behind.moveTo(3, 18).lineTo(3, 5.5f);
      behind.arcTo(Around(5.5f, 5.5f, 2.5f), 180, 90, false);
      behind.lineTo(18, 3);
      pen.Stroke(behind.detach());
      canvas->restore();
      Painter text(canvas);
      text.Text(count >= 100 ? u":D" : base::NumberToString16(count), {count >= 10 ? 10.f : 12.f, true}, paint,
                gfx::Rect(P(7), P(7), P(16), P(16)), Align::kCenter);
    };
    if (SkColorGetA(light)) {
      canvas->save();
      canvas->translate(0, 1);
      draw(light);
      canvas->restore();
    }
    draw(color);
  });
  painter.Image(image, Middle(box, gfx::Size(size, size)));
}

void DrawLogo(Painter& painter, const gfx::Rect& box) {
  const SkBitmap& image = Drawn("logo " + base::NumberToString(box.width()), box.size(), [&](SkCanvas* canvas) {
    canvas->scale(box.width() / 152.f, box.width() / 152.f);
    Pen ink(canvas, Rgb(0x1d1d26)), white(canvas, SK_ColorWHITE);
    ink.Box(2, 2, 148, 148, 30);
    white.Disc(76, 76, 57);
    ink.Ring(76, 76, 26, 6);
    ink.Line({{76, 50}, {128, 50}}, 6);
    ink.Line({{98.5f, 89}, {72.5f, 134}}, 6);
    ink.Line({{53.5f, 89}, {27.5f, 44}}, 6);
    ink.Shape({{62, 64}, {70.5f, 64}, {76.5f, 79.5f}, {82.5f, 64}, {91, 64}, {80.5f, 89}, {72.5f, 89}});
  });
  painter.Image(image, box);
}

void DrawToolbar(Painter& painter, const gfx::Rect& box, bool at_bottom) {
  const Palette& c = Colors();
  painter.Gradient(box, c.bar_top, c.bar_bottom);
  if (at_bottom) {
    painter.Fill(gfx::Rect(box.x(), box.y(), box.width(), 1), c.bar_edge);
    painter.Fill(gfx::Rect(box.x(), box.y() + 1, box.width(), 1), c.bar_line);
  } else {
    painter.Fill(gfx::Rect(box.x(), box.y(), box.width(), 1), c.bar_line);
    painter.Fill(gfx::Rect(box.x(), box.bottom() - 1, box.width(), 1), c.bar_edge);
  }
}

void DrawBox(Painter& painter, const gfx::Rect& box, float radius, SkColor edge_top, SkColor edge_bottom, SkColor top,
             SkColor bottom) {
  const float r = radius * PointScale();
  {
    Painter::Clip clip(painter, gfx::RectF(box), r);
    painter.Gradient(box, edge_top, edge_bottom);
  }
  gfx::Rect inside = box;
  inside.Inset(1);
  Painter::Clip clip(painter, gfx::RectF(inside), r - 1);
  painter.Gradient(inside, top, bottom);
}

void DrawField(Painter& painter, const gfx::Rect& box) {
  const Palette& c = Colors();
  const float r = 4 * PointScale();
  if (!c.dark) {
    painter.Round(gfx::RectF(box.x(), box.y() + 1, box.width(), box.height() - 1), r, WithAlpha(c.icon_light, 0.47f));
  }
  DrawBox(painter, gfx::Rect(box.x(), box.y(), box.width(), box.height() - 1), 4, c.field_edge_top, c.field_edge, c.field,
          c.field_bottom);
  painter.Fill(gfx::Rect(box.x() + P(3), box.y() + 1, box.width() - 2 * P(3), 1), SkColorSetA(SK_ColorBLACK, c.dark ? 77 : 23));
}

void DrawPressed(Painter& painter, const gfx::Rect& box) {
  const bool dark = Colors().dark;
  DrawBox(painter, box, 4, Rgb(dark ? 0x101010 : 0x707070), Rgb(dark ? 0x4e4e4e : 0x969696), Rgb(dark ? 0x1c1c1c : 0xd2d2d2),
          Rgb(dark ? 0x2a2a2a : 0xc2c2c2));
}

void DrawTile(Painter& painter, const gfx::Rect& box, bool empty) {
  const Palette& c = Colors();
  painter.Gradient(box, c.tile, c.tile_bottom);
  const SkColor edge = empty ? WithAlpha(c.tile_edge, 0.55f) : c.tile_edge;
  painter.Fill(gfx::Rect(box.x(), box.y(), box.width(), 1), edge);
  painter.Fill(gfx::Rect(box.x(), box.bottom() - 1, box.width(), 1), edge);
  painter.Fill(gfx::Rect(box.x(), box.y() + 1, 1, box.height() - 2), edge);
  painter.Fill(gfx::Rect(box.right() - 1, box.y() + 1, 1, box.height() - 2), edge);
}

void DrawCardHead(Painter& painter, const gfx::Rect& box) {
  const Palette& c = Colors();
  painter.Gradient(box, Rgb(c.dark ? 0x2c2c2c : 0xf6f6f6), Rgb(c.dark ? 0x232323 : 0xededed));
  painter.Fill(gfx::Rect(box.x(), box.bottom() - 1, box.width(), 1), c.divider);
}

void DrawStack(Painter& painter, const gfx::Rect& box) {
  const bool dark = Colors().dark;
  const SkColor bottom = Rgb(dark ? 0x0c0c0c : 0x222222);
  const int high = std::min(box.height(), P(260));
  painter.Gradient(gfx::Rect(box.x(), box.y(), box.width(), high), Rgb(dark ? 0x1c1c1c : 0x373737), bottom);
  if (box.height() > high) {
    painter.Fill(gfx::Rect(box.x(), box.y() + high, box.width(), box.height() - high), bottom);
  }
}

void DrawCard(Painter& painter, const gfx::Rect& box) {
  const Palette& c = Colors();
  const float r = 5 * PointScale();
  Painter::Clip clip(painter, gfx::RectF(box.x(), box.y(), box.width(), box.height() + r), r);
  const int title = P(kCardTitleHeight);
  painter.Gradient(gfx::Rect(box.x(), box.y(), box.width(), title), c.card_line, c.card_bottom);
  if (box.height() > title) {
    painter.Fill(gfx::Rect(box.x(), box.y() + title, box.width(), box.height() - title), c.card_bottom);
  }
  SkPath edge = SkPath::RRect(SkRect::MakeXYWH(box.x() + 0.5f, box.y() + 0.5f, box.width() - 1, box.height() + r), r, r);
  painter.Stroke(edge, c.dark ? Rgb(0x606060) : Rgb(0xfdfdfd), 1);
}

// The piece of a card's frame that has the title: the page's picture ends along
// its left side, which slants, and its foot.
void DrawCardTitle(Painter& painter, const gfx::Rect& box) {
  const Palette& c = Colors();
  const float s = PointScale();
  const float left = box.x(), top = box.y(), right = box.right(), foot = box.bottom() - s;
  SkPathBuilder path;
  path.moveTo(left, top);
  path.cubicTo(left + 4.5f * s, top, left + 6.5f * s, top + 1.5f * s, left + 8 * s, top + 5 * s);
  path.lineTo(left + 15.5f * s, foot - 4 * s);
  path.cubicTo(left + 16.8f * s, foot - s, left + 18.5f * s, foot, left + 22 * s, foot);
  path.lineTo(right, foot);
  painter.Stroke(path.snapshot(), SkColorSetA(SK_ColorBLACK, 102), 2);
  path.lineTo(right, top);
  path.close();
  Painter::Clip clip(painter, path.detach());
  // (As the card's frame there, of which it is a piece: 3 points down.)
  painter.Gradient(gfx::Rect(box.x(), box.y() - P(3), box.width(), P(kCardTitleHeight)), c.card_line, c.card_bottom);
}

void DrawCardShadow(Painter& painter, const gfx::Rect& box) {
  painter.Gradient(box, SK_ColorTRANSPARENT, SkColorSetA(SK_ColorBLACK, 89));
}

gfx::Size SwitchSize() {
  return gfx::Size(P(66), P(27));
}

// |on| from 0 to 1.
void MakeSwitch(Painter& painter, const gfx::Rect& box, float on) {
  const bool dark = Colors().dark;
  const float r = box.height() / 2.f;
  const SkColor off_top = Rgb(dark ? 0x3a3a3a : 0xd8d8d8), off_bottom = Rgb(dark ? 0x4a4a4a : 0xf5f5f5);
  {
    Painter::Clip clip(painter, gfx::RectF(box), r);
    painter.Fill(box, Rgb(dark ? 0x101010 : 0x9a9a9a));
    gfx::Rect inside = box;
    inside.Inset(1);
    Painter::Clip inner(painter, gfx::RectF(inside), r - 1);
    painter.Gradient(inside, off_top, off_bottom);
    const int knob = box.x() + static_cast<int>((box.width() - box.height()) * on);
    // The blue goes with the knob, and each side has its sign: a line and a ring.
    painter.Gradient(gfx::Rect(box.x(), box.y(), knob + box.height() / 2 - box.x(), box.height()), Rgb(0x0b63c8), Rgb(0x2f97f7));
    const float middle = box.y() + r, half = 5 * PointScale();
    const float line = knob - (box.width() - box.height()) / 2.f;
    painter.Round(gfx::RectF(line - 1, middle - half, 2, 2 * half), 1, SK_ColorWHITE);
    const float ring = knob + box.height() + (box.width() - box.height()) / 2.f - PointScale();
    painter.Stroke(SkPath::Circle(ring, middle, half), Rgb(0x8a8a8a), 2);
  }
  const float x = box.x() + (box.width() - box.height()) * on;
  painter.Round(gfx::RectF(x, box.y(), box.height(), box.height()), r, Rgb(dark ? 0x202020 : 0x8f8f8f));
  const gfx::Rect face(static_cast<int>(x) + 1, box.y() + 1, box.height() - 2, box.height() - 2);
  Painter::Clip clip(painter, gfx::RectF(x + 1, box.y() + 1, box.height() - 2, box.height() - 2), r - 1);
  painter.Gradient(gfx::Rect(face.x() - 1, face.y(), face.width() + 3, face.height()), Rgb(0xd2d2d2), Rgb(0xfcfcfc));
}

void DrawSwitch(Painter& painter, const gfx::Rect& at, bool on) {
  const std::string key = std::string(on ? "switch on" : "switch off") + (Colors().dark ? " dark" : "");
  painter.Image(Drawn(key, at.size(), [&](SkCanvas* canvas) {
    Painter picture(canvas);
    MakeSwitch(picture, gfx::Rect(at.size()), on ? 1 : 0);
  }), at);
}

}  // namespace venetium
