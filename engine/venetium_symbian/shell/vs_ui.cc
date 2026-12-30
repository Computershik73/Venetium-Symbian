// Copyright 2026 The Venetium-symbian Authors. GPL-3.0 (see LICENSE).

#include "venetium_symbian/shell/vs_ui.h"

#include <math.h>
#include <string.h>
#include <sys/mman.h>
#include <vs_host.h>

#include <algorithm>
#include <list>
#include <tuple>

#include "base/compiler_specific.h"
#include "base/functional/bind.h"
#include "base/logging.h"
#include "base/no_destructor.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/single_thread_task_runner.h"
#include "cc/paint/skia_paint_canvas.h"
#include "third_party/skia/include/core/SkCanvas.h"
#include "third_party/skia/include/core/SkImage.h"
#include "third_party/skia/include/core/SkPaint.h"
#include "third_party/skia/include/core/SkRRect.h"
#include "ui/gfx/canvas.h"
#include "ui/gfx/font_list.h"
#include "ui/gfx/render_text.h"

extern "C" long vs_syscall(long n, long a, long b, long c, long d, long e, long f);

namespace venetium {

namespace {

float g_scale = 1.2f;

// How far a finger goes before it is a drag, in points.
constexpr float kSlop = 7;
constexpr int kHoldMs = 550;
// A row in a list is lit only if the finger stays a moment: most begin to scroll.
constexpr int kPressMs = 70;

SkRect ToSk(const gfx::Rect& r) {
  return SkRect::MakeXYWH(r.x(), r.y(), r.width(), r.height());
}
SkRect ToSk(const gfx::RectF& r) {
  return SkRect::MakeXYWH(r.x(), r.y(), r.width(), r.height());
}

SkColor Between(SkColor a, SkColor b, float t) {
  auto mix = [t](unsigned x, unsigned y) { return static_cast<unsigned>(x + (static_cast<float>(y) - x) * t + 0.5f); };
  return SkColorSetARGB(mix(SkColorGetA(a), SkColorGetA(b)), mix(SkColorGetR(a), SkColorGetR(b)),
                        mix(SkColorGetG(a), SkColorGetG(b)), mix(SkColorGetB(a), SkColorGetB(b)));
}

std::u16string& EraseWord() {
  static base::NoDestructor<std::u16string> word(u"Delete");
  return *word;
}

const gfx::FontList& Fonts(Font font) {
  // (A handful of sizes in all.)
  static base::NoDestructor<std::vector<std::pair<int, std::unique_ptr<gfx::FontList>>>> known;
  const int size = std::max(6, P(font.size));
  const int key = size * 2 + font.bold;
  for (auto& [k, list] : *known) {
    if (k == key) {
      return *list;
    }
  }
  known->emplace_back(key, std::make_unique<gfx::FontList>(std::vector<std::string>{"sans-serif"}, gfx::Font::NORMAL, size,
                                                           font.bold ? gfx::Font::Weight::BOLD : gfx::Font::Weight::NORMAL));
  return *known->back().second;
}

// Text once shaped: what is drawn again and again is, on a phone, far dearer to
// shape than to draw.
struct Shaped {
  std::u16string text;
  int size, width, kind;
  std::unique_ptr<gfx::RenderText> render;
};
constexpr size_t kMostShaped = 60;

gfx::RenderText& Shape(const std::u16string& text, Font font, int width, int kind) {
  static base::NoDestructor<std::list<Shaped>> known;
  const int size = P(font.size) * 2 + font.bold;
  for (auto it = known->begin(); it != known->end(); ++it) {
    if (it->size == size && it->width == width && it->kind == kind && it->text == text) {
      known->splice(known->begin(), *known, it);
      return *known->front().render;
    }
  }
  std::unique_ptr<gfx::RenderText> render = gfx::RenderText::CreateRenderText();
  render->SetFontList(Fonts(font));
  render->SetHorizontalAlignment(gfx::ALIGN_LEFT);
  render->SetCursorEnabled(false);
  // (An address may be of a million letters.)
  render->set_truncate_length(kind & 16 ? 4000 : 400);
  if (kind & 16) {
    render->SetMultiline(true);
    render->SetWordWrapBehavior(gfx::WRAP_LONG_WORDS);
    render->SetVerticalAlignment(gfx::ALIGN_TOP);
    render->SetDisplayRect(gfx::Rect(0, 0, std::max(1, width), 100000));
  } else if (width > 0) {
    static constexpr gfx::ElideBehavior kElide[] = {gfx::ELIDE_TAIL, gfx::NO_ELIDE, gfx::ELIDE_MIDDLE, gfx::ELIDE_HEAD};
    render->SetElideBehavior(UNSAFE_TODO(kElide[kind & 3]));
    render->SetDisplayRect(gfx::Rect(0, 0, width, 1000));
  }
  render->SetText(text);
  known->push_front({text, size, width, kind, std::move(render)});
  if (known->size() > kMostShaped) {
    known->pop_back();
  }
  return *known->front().render;
}

}  // namespace

int P(float points) {
  return static_cast<int>(lround(points * g_scale));
}

float PointScale() {
  return g_scale;
}

void SetPointScale(float scale) {
  g_scale = scale;
}

void SetEraseWord(const std::u16string& word) {
  EraseWord() = word;
}

void Later(int ms, Action action) {
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostDelayedTask(
      FROM_HERE, base::BindOnce([](Action action) { action(); }, std::move(action)), base::Milliseconds(ms));
}

double NowSeconds() {
  return base::Time::Now().InSecondsFSinceUnixEpoch();
}

SkColor WithAlpha(SkColor color, float alpha) {
  return SkColorSetA(color, static_cast<unsigned>(SkColorGetA(color) * alpha + 0.5f));
}

int TextWidth(const std::u16string& text, Font font) {
  return text.empty() ? 0 : Shape(text, font, 0, 1).GetContentWidth();
}

Font Fitting(const std::u16string& text, Font font, int width, float least) {
  while (font.size > least && TextWidth(text, font) > width) {
    font.size -= 1;
  }
  return font;
}

int TextHeight(const std::u16string& text, Font font, int width) {
  return text.empty() ? 0 : Shape(text, font, width, 16).GetStringSize().height();
}

// ---- drawing ------------------------------------------------------------------------------------------------

void Painter::Fill(const gfx::Rect& rect, SkColor color) {
  SkPaint paint;
  paint.setColor(color);
  canvas_->drawRect(ToSk(rect), paint);
}

// (Row by row: a rectangle of one colour is what Skia fills fastest.)
void Painter::Gradient(const gfx::Rect& rect, SkColor top, SkColor bottom) {
  const SkRect seen = canvas_->getLocalClipBounds();
  const int first = std::max(rect.y(), static_cast<int>(floorf(seen.top())));
  const int last = std::min(rect.bottom(), static_cast<int>(ceilf(seen.bottom())));
  SkPaint paint;
  int y = first;
  while (y < last) {
    const SkColor color = Between(top, bottom, (y - rect.y() + 0.5f) / rect.height());
    int end = y + 1;
    while (end < last && Between(top, bottom, (end - rect.y() + 0.5f) / rect.height()) == color) {
      ++end;
    }
    paint.setColor(color);
    canvas_->drawRect(SkRect::MakeLTRB(rect.x(), y, rect.right(), end), paint);
    y = end;
  }
}

void Painter::Round(const gfx::RectF& rect, float radius, SkColor color) {
  SkPaint paint;
  paint.setColor(color);
  paint.setAntiAlias(true);
  canvas_->drawRoundRect(ToSk(rect), radius, radius, paint);
}

void Painter::Path(const SkPath& path, SkColor color) {
  SkPaint paint;
  paint.setColor(color);
  paint.setAntiAlias(true);
  canvas_->drawPath(path, paint);
}

void Painter::Stroke(const SkPath& path, SkColor color, float width) {
  SkPaint paint;
  paint.setColor(color);
  paint.setAntiAlias(true);
  paint.setStyle(SkPaint::kStroke_Style);
  paint.setStrokeWidth(width);
  paint.setStrokeCap(SkPaint::kRound_Cap);
  paint.setStrokeJoin(SkPaint::kRound_Join);
  canvas_->drawPath(path, paint);
}

void Painter::Text(const std::u16string& text, Font font, SkColor color, const gfx::Rect& box, Align align, Elide elide) {
  if (text.empty() || box.IsEmpty() || canvas_->quickReject(ToSk(box))) {
    return;
  }
  // (Where all of it has room there is nothing to shorten, and its width is the
  // same wherever it is drawn.)
  const int whole = TextWidth(text, font);
  const bool fits = whole <= box.width();
  static constexpr int kKinds[] = {0, 1, 2, 3};
  gfx::RenderText& render = Shape(text, font, fits ? 0 : box.width(), fits ? 1 : UNSAFE_TODO(kKinds[static_cast<int>(elide)]));
  const int width = fits ? whole : render.GetContentWidth();
  const int height = render.GetStringSize().height();
  int x = box.x();
  if (fits && align != Align::kLeft) {
    x += align == Align::kRight ? box.width() - width : (box.width() - width) / 2;
  }
  render.SetColor(color);
  render.SetVerticalAlignment(gfx::ALIGN_TOP);
  render.SetDisplayRect(gfx::Rect(x, box.y() + (box.height() - height) / 2, fits ? width + 2 : box.width(), height));
  if (!fits && elide == Elide::kFade) {
    Clip clip(*this, gfx::RectF(box));
    cc::SkiaPaintCanvas paint(canvas_);
    gfx::Canvas canvas(&paint, 1.f);
    render.Draw(&canvas);
    return;
  }
  cc::SkiaPaintCanvas paint(canvas_);
  gfx::Canvas canvas(&paint, 1.f);
  render.Draw(&canvas);
}

void Painter::Marked(const std::u16string& text, Font font, SkColor color, size_t from, size_t to, Font mark,
                     SkColor mark_color, const gfx::Rect& box) {
  if (from >= to || to > text.size()) {
    Text(text, font, color, box);
    return;
  }
  const struct {
    std::u16string part;
    Font font;
    SkColor color;
  } parts[] = {{text.substr(0, from), font, color}, {text.substr(from, to - from), mark, mark_color}, {text.substr(to), font, color}};
  gfx::Rect left = box;
  for (const auto& part : parts) {
    const int width = TextWidth(part.part, part.font);
    Text(part.part, part.font, part.color, left);
    if (width >= left.width()) {
      break;
    }
    left.Inset(gfx::Insets::TLBR(0, width, 0, 0));
  }
}

void Painter::Lines(const std::u16string& text, Font font, SkColor color, const gfx::Rect& box, Align align) {
  if (text.empty() || box.IsEmpty() || canvas_->quickReject(ToSk(box))) {
    return;
  }
  gfx::RenderText& render = Shape(text, font, box.width(), 16 | (align == Align::kCenter ? 32 : 0));
  render.SetHorizontalAlignment(align == Align::kCenter  ? gfx::ALIGN_CENTER
                                : align == Align::kRight ? gfx::ALIGN_RIGHT
                                                         : gfx::ALIGN_LEFT);
  render.SetColor(color);
  render.SetDisplayRect(box);
  cc::SkiaPaintCanvas paint(canvas_);
  gfx::Canvas canvas(&paint, 1.f);
  render.Draw(&canvas);
}

void Painter::Image(const SkBitmap& image, const gfx::Rect& to, float alpha) {
  Image(image, gfx::RectF(image.width(), image.height()), to, alpha);
}

void Painter::Image(const SkBitmap& image, const gfx::RectF& from, const gfx::Rect& to, float alpha) {
  if (image.drawsNothing() || canvas_->quickReject(ToSk(to))) {
    return;
  }
  SkPaint paint;
  paint.setAlphaf(alpha);
  const bool same = from.width() == to.width() && from.height() == to.height();
  canvas_->drawImageRect(image.asImage(), ToSk(from), ToSk(to),
                         same ? SkSamplingOptions() : SkSamplingOptions(SkFilterMode::kLinear), &paint,
                         SkCanvas::kStrict_SrcRectConstraint);
}

Painter::Clip::Clip(Painter& painter, const gfx::RectF& rect, float radius) : canvas_(painter.canvas()) {
  canvas_->save();
  if (radius > 0) {
    canvas_->clipRRect(SkRRect::MakeRectXY(ToSk(rect), radius, radius), true);
  } else {
    canvas_->clipRect(ToSk(rect));
  }
}

Painter::Clip::Clip(Painter& painter, const SkPath& path) : canvas_(painter.canvas()) {
  canvas_->save();
  canvas_->clipPath(path, true);
}

Painter::Clip::~Clip() {
  canvas_->restore();
}

// ---- views ----------------------------------------------------------------------------------------------------

View::View() = default;

View::~View() {
  Root::Get().Forget(this);
}

void View::Insert(std::unique_ptr<View> view, size_t at) {
  view->parent_ = this;
  View* raw = view.get();
  children_.insert(children_.begin() + std::min(at, children_.size()), std::move(view));
  raw->Redraw();
  if (!parent_) {
    Root::Get().PlacesChanged();
  }
}

std::unique_ptr<View> View::Take(View* view) {
  for (auto it = children_.begin(); it != children_.end(); ++it) {
    if (it->get() == view) {
      view->Redraw();
      std::unique_ptr<View> taken = std::move(*it);
      children_.erase(it);
      taken->parent_ = nullptr;
      if (!parent_) {
        Root::Get().PlacesChanged();
      }
      return taken;
    }
  }
  return nullptr;
}

void View::RemoveAll() {
  Redraw();
  children_.clear();
}

void View::Discard() {
  if (!parent_) {
    return;
  }
  Root::Get().Forget(this);
  std::unique_ptr<View> self = parent_->Take(this);
  base::SingleThreadTaskRunner::GetCurrentDefault()->DeleteSoon(FROM_HERE, std::move(self));
}

void View::SetFrame(const gfx::Rect& frame) {
  if (frame == frame_) {
    return;
  }
  Redraw();
  const bool resized = frame.size() != frame_.size();
  frame_ = frame;
  Redraw();
  if (parent_ && !parent_->parent_) {
    Root::Get().PlacesChanged();
  }
  if (resized) {
    Layout();
  }
}

gfx::Point View::OriginInWindow() const {
  gfx::Point origin;
  for (const View* view = this; view; view = view->parent_) {
    origin += view->frame_.OffsetFromOrigin();
    origin.Offset(0, view->slide_);
  }
  return origin;
}

void View::SetHidden(bool hidden) {
  if (hidden == hidden_) {
    return;
  }
  Redraw();
  hidden_ = hidden;
  Redraw();
  if (parent_ && !parent_->parent_) {
    Root::Get().PlacesChanged();
  }
}

void View::SetAlpha(float alpha) {
  if (alpha != alpha_) {
    alpha_ = alpha;
    Redraw();
  }
}

void View::SetSlide(int slide) {
  if (slide != slide_) {
    slide_ = slide;
    Root::Get().PlacesChanged();
  }
}

void View::Redraw(const gfx::Rect& part) {
  gfx::Rect rect = part;
  const View* view = this;
  for (;; view = view->parent_) {
    if (view->hidden_) {
      return;
    }
    rect.Intersect(gfx::Rect(view->frame_.size()));
    if (rect.IsEmpty()) {
      return;
    }
    rect += view->frame_.OffsetFromOrigin();
    if (!view->parent_) {
      break;
    }
  }
  if (view == Root::Get().window()) {
    Root::Get().Invalidate(rect);
  }
}

// |part| in the view's own pixels.
void View::DrawAll(Painter& painter, const gfx::Rect& part) {
  Draw(painter);
  // What a view in front covers whole need not be drawn.
  size_t first = 0;
  for (size_t i = children_.size(); i-- > 0;) {
    const View& child = *children_[i];
    if (!child.hidden_ && child.IsOpaque() && child.frame_.Contains(part)) {
      first = i;
      break;
    }
  }
  for (size_t i = first; i < children_.size(); ++i) {
    View& child = *children_[i];
    gfx::Rect inside = part;
    inside.Intersect(child.frame_);
    if (child.hidden_ || inside.IsEmpty() || child.alpha_ <= 0) {
      continue;
    }
    SkCanvas* canvas = painter.canvas();
    canvas->save();
    canvas->clipRect(ToSk(inside));
    if (child.alpha_ < 1) {
      const SkRect bounds = ToSk(inside);
      canvas->saveLayerAlphaf(&bounds, child.alpha_);
    }
    canvas->translate(child.frame_.x(), child.frame_.y());
    inside -= child.frame_.OffsetFromOrigin();
    child.DrawAll(painter, inside);
    if (child.alpha_ < 1) {
      canvas->restore();
    }
    canvas->restore();
  }
}

// ---- animations -------------------------------------------------------------------------------------------------

Animation::Animation() = default;
Animation::~Animation() = default;

void Animation::Run(int ms, std::function<void(float)> step, Action done) {
  timer_.Stop();
  ms_ = ms;
  step_ = std::move(step);
  done_ = std::move(done);
  began_ = base::TimeTicks::Now();
  step_(0);
  timer_.Start(FROM_HERE, base::Milliseconds(16), base::BindRepeating(&Animation::Tick, base::Unretained(this)));
}

void Animation::Stop() {
  timer_.Stop();
  step_ = {};
  done_ = {};
}

void Animation::Finish() {
  if (running()) {
    ms_ = 0;
    Tick();
  }
}

void Animation::Tick() {
  const float t = ms_ > 0 ? (base::TimeTicks::Now() - began_).InMillisecondsF() / ms_ : 1;
  if (t < 1) {
    const float left = 1 - t;
    step_(1 - left * left * left);
    return;
  }
  timer_.Stop();
  auto step = std::move(step_);
  Action done = std::move(done_);
  step(1);
  if (done) {
    done();  // (It may take this animation with it.)
  }
}

// ---- buttons and words --------------------------------------------------------------------------------------------

Button::Button() = default;
Button::~Button() = default;

void Button::SetEnabled(bool enabled) {
  if (enabled != enabled_) {
    enabled_ = enabled;
    Redraw();
  }
}

void Button::SetPressed(bool pressed) {
  if (pressed != pressed_) {
    pressed_ = pressed;
    Redraw();
  }
}

bool Button::TouchDown(const gfx::Point& at) {
  if (!enabled_) {
    return true;  // (Nothing behind it is meant either.)
  }
  down_ = true;
  SetPressed(true);
  return true;
}

void Button::TouchMoved(const gfx::Point& at) {
  gfx::Rect near = bounds();
  near.Outset(P(20));
  SetPressed(down_ && near.Contains(at));
}

void Button::TouchUp(const gfx::Point& at) {
  const bool tap = down_ && pressed_;
  down_ = false;
  SetPressed(false);
  if (tap && on_tap) {
    Action action = on_tap;
    action();  // (The button may be gone after it.)
  }
}

void Button::TouchCancelled() {
  down_ = false;
  SetPressed(false);
}

bool Button::LongPress(const gfx::Point& at) {
  if (!on_hold || !down_) {
    return false;
  }
  down_ = false;
  SetPressed(false);
  Action action = on_hold;
  action();
  return true;
}

Label::Label(Font font, SkColor color, Align align) : font_(font), color_(color), align_(align) {}
Label::~Label() = default;

void Label::SetText(const std::u16string& text) {
  if (text != text_) {
    text_ = text;
    Redraw();
  }
}

void Label::SetColor(SkColor color) {
  if (color != color_) {
    color_ = color;
    Redraw();
  }
}

void Label::Draw(Painter& painter) {
  if (lines_) {
    painter.Lines(text_, font_, color_, bounds(), align_);
  } else {
    painter.Text(text_, font_, color_, bounds(), align_);
  }
}

// ---- lists ------------------------------------------------------------------------------------------------------------

class Scroller::Bar : public View {
 public:
  void Draw(Painter& painter) override {
    painter.Round(gfx::RectF(bounds()), width() / 2.f, SkColorSetARGB(110, 110, 110, 110));
  }
};

Scroller::Scroller() {
  content_ = Make<View>();
  bar_ = Make<Bar>();
  bar_->SetHidden(true);
}

Scroller::~Scroller() = default;

int Scroller::MostOffset() const {
  return std::max(0, content_height_ - height());
}

void Scroller::SetContentHeight(int height) {
  content_height_ = height;
  Layout();
}

void Scroller::Layout() {
  offset_ = std::clamp(offset_, 0, MostOffset());
  content_->SetFrame(gfx::Rect(0, -offset_, width(), std::max(content_height_, height())));
}

void Scroller::ScrollTo(int offset) {
  offset = std::clamp(offset, 0, MostOffset());
  if (offset == offset_) {
    return;
  }
  const int down = offset_ - offset;
  offset_ = offset;
  bool shifted = false;
  if (plain_ground_) {
    // (The bar is moved with the rest, so its place is to be drawn anew.)
    bar_->Redraw();
    shifted = Root::Get().Shift(this, gfx::Rect(OriginInWindow(), gfx::Size(width(), std::max(0, height() - foot_))), down);
    if (shifted && foot_) {
      Redraw(gfx::Rect(0, height() - foot_, width(), foot_));
    }
  }
  if (shifted) {
    content_->MoveQuietly(gfx::Point(0, -offset_));
  } else {
    content_->SetFrame(gfx::Rect(0, -offset_, width(), content_->height()));
  }
  if (on_scroll) {
    on_scroll();
  }
}

void Scroller::FlashBar() {
  if (MostOffset() <= 0 || height() <= 0) {
    bar_->SetHidden(true);
    return;
  }
  const int gap = P(2);
  const int track = height() - 2 * gap;
  const int length = std::max(P(24), static_cast<int>(static_cast<int64_t>(track) * height() / content_height_));
  const int y = gap + static_cast<int>(static_cast<int64_t>(track - length) * offset_ / MostOffset());
  bar_->SetFrame(gfx::Rect(width() - gap - P(3), y, P(3), length));
  bar_->SetHidden(false);
  bar_timer_.Start(FROM_HERE, base::Milliseconds(700), base::BindOnce([](Bar* bar) { bar->SetHidden(true); },
                                                                      base::Unretained(bar_.get())));
}

void Scroller::DragBegan() {
  StopMoving();
  at_ = offset_;
}

void Scroller::DragBy(int dy) {
  at_ = std::clamp<double>(at_ - dy, 0, MostOffset());
  ScrollTo(static_cast<int>(lround(at_)));
  FlashBar();
}

void Scroller::DragEnded(float velocity) {
  if (fabsf(velocity) < 40) {
    return;
  }
  velocity_ = std::clamp(-velocity, -6000.f, 6000.f);
  at_ = offset_;
  last_ = base::TimeTicks::Now();
  timer_.Start(FROM_HERE, base::Milliseconds(16), base::BindRepeating(&Scroller::Tick, base::Unretained(this)));
}

bool Scroller::StopMoving() {
  const bool moving = timer_.IsRunning();
  timer_.Stop();
  velocity_ = 0;
  return moving;
}

// (As UIScrollView slows down: by 0.998 each millisecond.)
void Scroller::Tick() {
  const base::TimeTicks now = base::TimeTicks::Now();
  const float ms = std::min(200.0, (now - last_).InMillisecondsF());
  last_ = now;
  const float slower = powf(0.998f, ms);
  at_ += velocity_ * (1 - slower) / 2;  // (The integral: 1 / -ln 0.998 is 500 ms.)
  velocity_ *= slower;
  const bool end = at_ <= 0 || at_ >= MostOffset() || fabsf(velocity_) < 15;
  if (end) {
    timer_.Stop();
  }
  FlashBar();
  ScrollTo(static_cast<int>(lround(at_)));
}

Row::Row() = default;
Row::Row(Row&&) = default;
Row& Row::operator=(Row&&) = default;
Row::~Row() = default;

// All rows in one view.
class Table::Rows : public View {
 public:
  explicit Rows(Table* table) : table_(table) {}

  int RowAt(int y) const {
    const std::vector<int>& tops = table_->tops_;
    const auto it = std::upper_bound(tops.begin(), tops.end(), y);
    const int row = static_cast<int>(it - tops.begin()) - 1;
    return row >= 0 && row < table_->row_count() && y < tops[row] + table_->rows_[row].height ? row : -1;
  }

  void Forget() {
    pressed_ = down_ = asking_ = -1;
    moved_ = 0;
  }

  void Draw(Painter& painter) override {
    const SkRect seen = painter.canvas()->getLocalClipBounds();
    if (table_->background_ != SK_ColorTRANSPARENT) {
      painter.Fill(bounds(), table_->background_);
    }
    const int top = static_cast<int>(seen.top());
    const int bottom = static_cast<int>(ceilf(seen.bottom()));
    const std::vector<int>& tops = table_->tops_;
    size_t row = std::upper_bound(tops.begin(), tops.end(), top) - tops.begin();
    for (row = row ? row - 1 : 0; row < tops.size() && tops[row] < bottom; ++row) {
      const gfx::Rect frame(0, tops[row], width(), table_->rows_[row].height);
      if (table_->rows_[row].draw && painter.canvas()->getLocalClipBounds().intersects(ToSk(frame))) {
        table_->rows_[row].draw(painter, frame, static_cast<int>(row) == pressed_);
      }
      if (static_cast<int>(row) == asking_) {
        const gfx::Rect button = EraseButton(asking_);
        painter.Fill(button, Rgb(0xd0342c));
        painter.Text(erase_word(), {14, true}, SK_ColorWHITE, button, Align::kCenter);
      }
    }
  }

  bool TouchDown(const gfx::Point& at) override {
    from_ = at;
    moved_ = 0;
    if (asking_ >= 0) {
      const int row = asking_;
      const bool yes = EraseButton(row).Contains(at);
      down_ = -1;
      SetAsking(-1);
      if (yes && table_->rows_[row].erase) {
        Action erase = table_->rows_[row].erase;
        erase();
      }
      return true;
    }
    down_ = RowAt(at.y());
    if (down_ >= 0 && table_->rows_[down_].tap) {
      SetPressed(down_);
    }
    return true;
  }

  void TouchMoved(const gfx::Point& at) override {
    const int dx = at.x() - from_.x();
    if (abs(dx) > P(12)) {
      SetPressed(-1);
      moved_ = dx;
    }
  }

  void TouchUp(const gfx::Point& at) override {
    const int row = down_;
    const bool tap = pressed_ >= 0;
    down_ = -1;
    SetPressed(-1);
    if (row < 0 || row >= table_->row_count()) {
      return;
    }
    if (moved_ && table_->rows_[row].erase && abs(moved_) > P(30)) {
      SetAsking(row);
    } else if (tap && !moved_ && table_->rows_[row].tap) {
      Action action = table_->rows_[row].tap;
      action();
    }
  }

  void TouchCancelled() override {
    down_ = -1;
    SetPressed(-1);
  }

  bool LongPress(const gfx::Point& at) override {
    if (down_ < 0 || moved_ || !table_->rows_[down_].hold) {
      return false;
    }
    Action action = table_->rows_[down_].hold;
    TouchCancelled();
    action();
    return true;
  }

 private:
  static const std::u16string& erase_word() { return EraseWord(); }
  gfx::Rect EraseButton(int row) const {
    const int width = std::max(P(72), TextWidth(erase_word(), {14, true}) + P(24));
    return gfx::Rect(this->width() - width, table_->tops_[row], width, table_->rows_[row].height);
  }
  void SetPressed(int row) {
    if (row != pressed_) {
      RedrawRow(pressed_);
      pressed_ = row;
      RedrawRow(pressed_);
    }
  }
  void SetAsking(int row) {
    RedrawRow(asking_);
    asking_ = row;
    RedrawRow(asking_);
  }
  void RedrawRow(int row) {
    if (row >= 0 && row < table_->row_count()) {
      Redraw(gfx::Rect(0, table_->tops_[row], width(), table_->rows_[row].height));
    }
  }

  raw_ptr<Table> table_;
  int pressed_ = -1, down_ = -1, asking_ = -1;
  int moved_ = 0;
  gfx::Point from_;
};

Table::Table() {
  view_ = content()->Make<Rows>(this);
}

Table::~Table() = default;

void Table::SetRows(std::vector<Row> rows) {
  view_->Forget();
  rows_ = std::move(rows);
  tops_.clear();
  int y = 0;
  for (const Row& row : rows_) {
    tops_.push_back(y);
    y += row.height;
  }
  SetContentHeight(y);
  view_->SetFrame(gfx::Rect(0, 0, width(), std::max(y, height())));
  view_->Redraw();
}

void Table::Layout() {
  Scroller::Layout();
  view_->SetFrame(gfx::Rect(0, 0, width(), std::max(height(), rows_.empty() ? 0 : tops_.back() + rows_.back().height)));
}

gfx::Rect Table::RowFrame(int row) const {
  return row >= 0 && row < row_count() ? gfx::Rect(0, tops_[row], width(), rows_[row].height) : gfx::Rect();
}

// ---- text that is typed ---------------------------------------------------------------------------------------------------

Field::Field(Font font, SkColor color, SkColor ground) : font_(font), color_(color), ground_(ground) {}

Field::~Field() {
  if (editing()) {
    Root::Get().SetField(nullptr);
    vs_syscall(VS_APP_edit, 0, 0, 0, 0, 0, 0);
  }
}

bool Field::editing() const {
  return Root::Get().field() == this;
}

void Field::SetColors(SkColor color, SkColor ground) {
  color_ = color;
  ground_ = ground;
  Redraw();
  if (editing()) {
    Tell(false, false);
  }
}

void Field::Tell(bool begin, bool select_all) {
  const gfx::Point origin = OriginInWindow();
  const std::string utf8 = base::UTF16ToUTF8(text);
  VsEdit edit = {};
  edit.x = origin.x();
  edit.y = origin.y();
  edit.width = width();
  edit.height = height();
  edit.font = P(font_.size);
  edit.color = color_ & 0xffffff;
  edit.ground = ground_ & 0xffffff;
  edit.flags = (begin ? VS_EDIT_BEGIN : 0) | (select_all ? VS_EDIT_ALL : 0) | (address ? VS_EDIT_ADDRESS : 0) |
               (secret ? VS_EDIT_SECRET : 0) | (lines ? VS_EDIT_LINES : 0) | (font_.bold ? VS_EDIT_BOLD : 0);
  edit.length = static_cast<int>(utf8.size());
  edit.text = utf8.c_str();
  vs_syscall(VS_APP_edit, reinterpret_cast<long>(&edit), 0, 0, 0, 0, 0);
}

void Field::Begin(bool select_all) {
  Field* before = Root::Get().field();
  if (before && before != this) {
    before->Ended();
  }
  Root::Get().SetField(this);
  Tell(true, select_all);
  Redraw();
}

void Field::End() {
  if (editing()) {
    Root::Get().SetField(nullptr);
    vs_syscall(VS_APP_edit, 0, 0, 0, 0, 0, 0);
    Redraw();
  }
}

void Field::TypeMore(const std::u16string& more) {
  const std::string utf8 = base::UTF16ToUTF8(more);
  if (editing()) {
    vs_syscall(VS_APP_edit_more, reinterpret_cast<long>(utf8.c_str()), utf8.size(), 0, 0, 0, 0);
  }
}

void Field::SetText(const std::u16string& new_text) {
  text = new_text;
  Redraw();
  if (editing()) {
    Tell(true, false);
  }
}

void Field::Layout() {
  if (editing()) {
    Tell(false, false);
  }
}

void Field::Draw(Painter& painter) {
  if (text.empty()) {
    painter.Text(placeholder, font_, placeholder_color, bounds());
  } else if (lines) {
    painter.Lines(text, font_, color_, bounds());
  } else if (secret) {
    painter.Text(std::u16string(text.size(), 0x2022), font_, color_, bounds());
  } else {
    painter.Text(text, font_, color_, bounds(), Align::kLeft, Elide::kFade);
  }
}

bool Field::TouchDown(const gfx::Point& at) {
  return true;
}

void Field::TouchUp(const gfx::Point& at) {
  if (!editing() && bounds().Contains(at)) {
    Begin(false);
  }
}

void Field::Edited(const std::u16string& new_text) {
  if (new_text != text) {
    text = new_text;
    Redraw();
    if (on_change) {
      on_change();
    }
  }
}

void Field::Entered() {
  if (on_enter) {
    on_enter();
  } else {
    End();
  }
}

void Field::Ended() {
  if (editing()) {
    Root::Get().SetField(nullptr);
    vs_syscall(VS_APP_edit, 0, 0, 0, 0, 0, 0);
    Redraw();
    if (on_end) {
      on_end();
    }
  }
}

// ---- the window ----------------------------------------------------------------------------------------------------------------

// static
Root& Root::Get() {
  static base::NoDestructor<Root> root;
  return *root;
}

Root::Root() : window_(new View) {}
Root::~Root() = default;

void Root::SetSize(const gfx::Size& size) {
  if (size == size_) {
    return;
  }
  CancelTouch();
  size_ = size;
  picture_.reset();
  rows_kept_ = 0;
  shift_ = 0;
  window_->SetFrame(gfx::Rect(size));
  Invalidate(gfx::Rect(size));
}

void Root::SetPage(const gfx::Rect& page) {
  if (page != page_) {
    page_ = page;
    PlacesChanged();
  }
}

void Root::PlacesChanged() {
  places_changed_ = true;
  Schedule();
}

void Root::Invalidate(const gfx::Rect& part) {
  Schedule();
  for (gfx::Rect& rect : dirty_) {
    if (rect.Contains(part)) {
      return;
    }
    if (part.Contains(rect)) {
      rect = part;
      return;
    }
  }
  dirty_.push_back(part);
  if (dirty_.size() > 8) {
    dirty_ = {gfx::UnionRects(base::span<const gfx::Rect>(dirty_))};
  }
}

bool Root::Shift(View* view, const gfx::Rect& area, int dy) {
  gfx::Rect inside = area;
  inside.Intersect(gfx::Rect(size_));
  if (inside != area || std::abs(dy) >= area.height() || (shift_ && shift_area_ != area) || view->slide()) {
    return false;
  }
  for (View* one = view; one->parent(); one = one->parent()) {
    if (one->hidden() || one->alpha() < 1 || !gfx::Rect(one->parent()->OriginInWindow(), one->parent()->frame().size()).Contains(area)) {
      return false;
    }
    bool over = false;
    for (const auto& other : one->parent()->children()) {
      if (other.get() == one) {
        over = true;
      } else if (over && !other->hidden() &&
                 gfx::Rect(other->OriginInWindow(), other->frame().size()).Intersects(area)) {
        return false;
      }
    }
    if (one->parent() != window_.get() && !one->parent()->parent()) {
      return false;  // (Not in the window.)
    }
  }
  shift_area_ = area;
  shift_ += dy;
  // What was to be drawn anew goes with the rest.
  for (gfx::Rect& rect : dirty_) {
    if (rect.Intersects(area)) {
      gfx::Rect moved = gfx::IntersectRects(rect, area);
      moved.Offset(0, dy);
      moved.Intersect(area);
      rect.Union(moved);
    }
  }
  Invalidate(dy > 0 ? gfx::Rect(area.x(), area.y(), area.width(), dy)
                    : gfx::Rect(area.x(), area.bottom() + dy, area.width(), -dy));
  return true;
}

void Root::Schedule() {
  if (scheduled_ || size_.IsEmpty()) {
    return;
  }
  scheduled_ = true;
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(&Root::Paint, base::Unretained(this)));
}

// The picture's memory: 0.9 MB on an E7, of which most of the time only the
// toolbar's rows are there.
bool Root::MakePicture() {
  const size_t size = static_cast<size_t>(size_.width()) * 4 * size_.height();
  void* memory = mmap(nullptr, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
  if (memory == MAP_FAILED) {
    return false;
  }
  rows_kept_ = size_.height();
  return picture_.installPixels(
      SkImageInfo::MakeN32Premul(size_.width(), size_.height()), memory, static_cast<size_t>(size_.width()) * 4,
      [](void* memory, void* size) { munmap(memory, reinterpret_cast<size_t>(size)); }, reinterpret_cast<void*>(size));
}

void Root::KeepRows(int rows) {
  const size_t row = static_cast<size_t>(size_.width()) * 4;
  const auto page = [row](int rows) { return (rows * row + 4095) & ~size_t{4095}; };
  const size_t all = page(size_.height()), have = page(rows_kept_), want = page(rows);
  char* memory = static_cast<char*>(picture_.getPixels());
  if (want > have) {
    // (With zeros: clear.)
    vs_syscall(VS_SYS_commit, reinterpret_cast<long>(UNSAFE_TODO(memory + have)), want - have, 0, 0, 0, 0);
    rows_kept_ = rows;
  } else if (want < have && all) {
    vs_syscall(VS_SYS_decommit, reinterpret_cast<long>(UNSAFE_TODO(memory + want)), have - want, 0, 0, 0, 0);
    rows_kept_ = rows;
  }
}

void Root::Paint() {
  scheduled_ = false;
  if (size_.IsEmpty() || (dirty_.empty() && !places_changed_)) {
    return;
  }
  if (!vs_syscall(VS_APP_ui, 0, 0, 0, 0, 0, 0)) {
    // (The last one is not on the screen yet.)
    scheduled_ = true;
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostDelayedTask(
        FROM_HERE, base::BindOnce(&Root::Paint, base::Unretained(this)), base::Milliseconds(4));
    return;
  }
  if (picture_.drawsNothing() && !MakePicture()) {
    return;
  }

  // The parts that are seen. Those that lie over each other are one.
  std::vector<VsUiPart> parts;
  gfx::Rect all;
  for (const auto& child : window_->children()) {
    gfx::Rect frame = child->frame();
    frame.Intersect(gfx::Rect(size_));
    if (child->hidden() || frame.IsEmpty()) {
      continue;
    }
    all.Union(frame);
    parts.push_back({static_cast<short>(frame.x()), static_cast<short>(frame.y()), static_cast<short>(frame.width()),
                     static_cast<short>(frame.height()), static_cast<short>(child->slide()),
                     static_cast<short>(!child->IsOpaque())});
  }
  auto rect = [](const VsUiPart& p) { return gfx::Rect(p.x, p.y, p.width, p.height); };
  auto as_part = [](const gfx::Rect& r, short slide, short blend) {
    return VsUiPart{static_cast<short>(r.x()), static_cast<short>(r.y()), static_cast<short>(r.width()),
                    static_cast<short>(r.height()), slide, blend};
  };
  for (bool again = true; again;) {
    again = false;
    for (size_t i = 0; i < parts.size() && !again; ++i) {
      for (size_t j = i + 1; j < parts.size() && !again; ++j) {
        const gfx::Rect under = rect(parts[i]), over = rect(parts[j]);
        if (!under.Intersects(over)) {
          continue;
        }
        if (!parts[j].blend && over.Contains(under)) {
          parts[i] = parts[j];
        } else if (parts[i].blend || !under.Contains(over)) {
          parts[i] = as_part(gfx::UnionRects(under, over), 0, 1);
        }
        parts.erase(parts.begin() + j);
        again = true;
      }
    }
  }
  if (parts.size() > VS_UI_PARTS) {
    parts.assign(1, as_part(all, 0, 1));
  }

  const int rows = std::max(all.bottom(), 1);
  if (rows > rows_kept_) {
    KeepRows(rows);
    drop_timer_.Stop();
  } else if (rows < rows_kept_ && !drop_timer_.IsRunning()) {
    drop_timer_.Start(FROM_HERE, base::Seconds(3), base::BindOnce([](Root* root) {
                        int rows = 1;
                        for (const auto& child : root->window_->children()) {
                          if (!child->hidden()) {
                            rows = std::max(rows, std::min(child->frame().bottom(), root->size_.height()));
                          }
                        }
                        if (!root->picture_.drawsNothing() && rows < root->rows_kept_) {
                          root->KeepRows(rows);
                        }
                      }, base::Unretained(this)));
  }

  gfx::Rect part;
  std::vector<gfx::Rect> dirty = std::move(dirty_);
  dirty_.clear();
  places_changed_ = false;
  if (shift_) {
    const size_t bytes = static_cast<size_t>(shift_area_.width()) * 4;
    const int rows = shift_area_.height() - std::abs(shift_);
    for (int i = 0; i < rows; ++i) {
      const int to = shift_ > 0 ? shift_area_.bottom() - 1 - i : shift_area_.y() + i;
      uint32_t* target = picture_.getAddr32(shift_area_.x(), to);
      UNSAFE_TODO(memmove(target, picture_.getAddr32(shift_area_.x(), to - shift_), bytes));
    }
    if (rows > 0) {
      part = shift_area_;
    }
    shift_ = 0;
  }
  for (gfx::Rect rect : dirty) {
    rect.Intersect(all);
    if (rect.IsEmpty()) {
      continue;
    }
    part.Union(rect);
    SkCanvas canvas(picture_);
    canvas.clipRect(ToSk(rect));
    canvas.clear(SK_ColorTRANSPARENT);
    Painter painter(&canvas);
    window_->DrawAll(painter, rect);
  }
  VsUi ui = {};
  ui.pixels = picture_.getPixels();
  ui.stride = static_cast<int>(picture_.rowBytes());
  ui.width = size_.width();
  ui.height = size_.height();
  ui.x = part.x();
  ui.y = part.y();
  ui.new_width = part.width();
  ui.new_height = part.height();
  // (Under a view that covers all of the window it is not to be seen.)
  gfx::Rect page = page_;
  for (const auto& child : window_->children()) {
    if (!child->hidden() && child->IsOpaque() && child->frame().Contains(gfx::Rect(size_))) {
      page = gfx::Rect();
    }
  }
  ui.page_x = page.x();
  ui.page_y = page.y();
  ui.page_width = page.width();
  ui.page_height = page.height();
  ui.ground = ground & 0xffffff;
  ui.count = static_cast<int>(parts.size());
  for (size_t i = 0; i < parts.size(); ++i) {
    UNSAFE_TODO(ui.parts[i]) = parts[i];
  }
  vs_syscall(VS_APP_ui, reinterpret_cast<long>(&ui), 0, 0, 0, 0, 0);
}

View* Root::HitTest(View* view, const gfx::Point& at, gfx::Point* inside) {
  const auto& children = view->children();
  for (size_t i = children.size(); i-- > 0;) {
    View* child = children[i].get();
    if (child->hidden() || child->alpha() <= 0) {
      continue;
    }
    gfx::Point p = at - child->frame().OffsetFromOrigin();
    p.Offset(0, -child->slide());
    if (!child->Contains(p)) {
      continue;
    }
    if (View* hit = HitTest(child, p, inside)) {
      return hit;
    }
    *inside = p;
    return child;
  }
  return nullptr;
}

bool Root::Covers(const gfx::Point& at) {
  gfx::Point inside;
  return HitTest(window_.get(), at, &inside) != nullptr;
}

gfx::Point Root::In(View* view, const gfx::Point& at) {
  return at - view->OriginInWindow().OffsetFromOrigin();
}

void Root::Hold() {
  if (pressed_ && !dragging_) {
    PressNow();
    View* view = pressed_;
    if (view && view->LongPress(In(view, last_at_))) {
      pressed_ = nullptr;
      scroller_ = nullptr;
    }
  }
}

void Root::PressNow() {
  press_timer_.Stop();
  if (to_press_ && pressed_) {
    to_press_ = false;
    View* view = pressed_;
    // (The nearest one that wants it.)
    while (view && view != window_.get() && !view->TouchDown(In(view, began_at_))) {
      view = view->parent();
    }
    if (pressed_) {  // (It is still there.)
      pressed_ = view == window_.get() ? nullptr : view;
    }
  }
}

bool Root::Touch(int phase, const gfx::Point& at) {
  if (phase == 0) {
    CancelTouch();
    if (on_touch) {
      on_touch(at);
    }
    gfx::Point inside;
    View* hit = HitTest(window_.get(), at, &inside);
    if (!hit) {
      return false;
    }
    vs_syscall(VS_SYS_scrolling, 1, 0, 0, 0, 0, 0);
    down_ = true;
    dragging_ = false;
    began_at_ = last_at_ = at;
    last_time_ = base::TimeTicks::Now();
    velocity_ = 0;
    pressed_ = hit;
    scroller_ = nullptr;
    for (View* view = hit; view; view = view->parent()) {
      if (Scroller* scroller = view->AsScroller()) {
        if (scroller->CanDrag()) {
          scroller_ = scroller;
          break;
        }
      }
    }
    if (scroller_ && scroller_->StopMoving()) {
      // (The finger stops the list, and means nothing in it.)
      pressed_ = nullptr;
      return true;
    }
    to_press_ = true;
    if (scroller_) {
      press_timer_.Start(FROM_HERE, base::Milliseconds(kPressMs), base::BindOnce(&Root::PressNow, base::Unretained(this)));
    } else {
      PressNow();
    }
    hold_timer_.Start(FROM_HERE, base::Milliseconds(kHoldMs), base::BindOnce(&Root::Hold, base::Unretained(this)));
    return true;
  }
  if (!down_) {
    return false;
  }
  if (phase == 3) {
    CancelTouch();
    return true;
  }
  const base::TimeTicks now = base::TimeTicks::Now();
  if (phase == 1) {
    const gfx::Vector2d all = at - began_at_;
    const int slop = P(kSlop);
    if (abs(all.x()) > slop || abs(all.y()) > slop) {
      hold_timer_.Stop();
    }
    if (!dragging_ && scroller_ && abs(all.y()) > slop && abs(all.y()) > abs(all.x())) {
      dragging_ = true;
      press_timer_.Stop();
      if (pressed_ && !to_press_) {
        pressed_->TouchCancelled();
      }
      pressed_ = nullptr;
      to_press_ = false;
      if (scroller_) {
        scroller_->DragBegan();
      }
      last_at_ = at;
      last_time_ = now;
      return true;
    }
    const gfx::Vector2d step = at - last_at_;
    const float seconds = std::max(0.001, (now - last_time_).InSecondsF());
    if (dragging_) {
      if (scroller_ && (step.y() || seconds > 0.05)) {
        scroller_->DragBy(step.y());
        velocity_ = velocity_ * 0.4f + 0.6f * step.y() / seconds;
        last_at_ = at;
        last_time_ = now;
      }
    } else {
      if (to_press_ && (abs(all.x()) > slop)) {
        PressNow();
      }
      last_at_ = at;
      last_time_ = now;
      if (pressed_ && !to_press_) {
        pressed_->TouchMoved(In(pressed_, at));
      }
    }
    return true;
  }
  // The finger goes.
  hold_timer_.Stop();
  down_ = false;
  EndDrag();
  if (dragging_) {
    dragging_ = false;
    if (scroller_) {
      const float rest = (now - last_time_).InMillisecondsF();
      scroller_->DragEnded(rest > 80 ? 0 : velocity_);
    }
  } else {
    PressNow();
    View* view = pressed_;
    pressed_ = nullptr;
    if (view) {
      view->TouchUp(In(view, at));
    }
  }
  pressed_ = nullptr;
  scroller_ = nullptr;
  return true;
}

void Root::EndDrag() {
  vs_syscall(VS_SYS_scrolling, 0, 0, 0, 0, 0, 0);
}

void Root::CancelTouch() {
  hold_timer_.Stop();
  press_timer_.Stop();
  if (down_) {
    EndDrag();
  }
  if (pressed_ && !to_press_) {
    pressed_->TouchCancelled();
  }
  down_ = dragging_ = to_press_ = false;
  pressed_ = nullptr;
  scroller_ = nullptr;
}

void Root::Forget(View* view) {
  auto within = [view](View* one) {
    for (; one; one = one->parent()) {
      if (one == view) {
        return true;
      }
    }
    return false;
  };
  if (pressed_ && within(pressed_)) {
    pressed_ = nullptr;
    to_press_ = false;
  }
  if (scroller_ && within(scroller_)) {
    scroller_ = nullptr;
  }
}

void Root::SetKeyboard(int height) {
  if (height != keyboard_) {
    keyboard_ = height;
    if (on_keyboard) {
      on_keyboard();
    }
  }
}

}  // namespace venetium
