// Copyright 2026 The Venetium-symbian Authors. GPL-3.0 (see LICENSE).
//
// What the interface is made of: views in a tree, as UIKit has them for the iOS
// port, whose interface this is (engine/venetium_ios/shell). They are drawn by
// Skia into one picture of the screen's size, clear where the page is seen; the
// program around the engine lays it over the page (vs_app.h, VS_APP_ui).
//
// All on the browser's main thread, in the screen's pixels: P() makes them of
// the iOS interface's points.
#ifndef VENETIUM_SYMBIAN_SHELL_VS_UI_H_
#define VENETIUM_SYMBIAN_SHELL_VS_UI_H_

#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/no_destructor.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "third_party/skia/include/core/SkCanvas.h"
#include "third_party/skia/include/core/SkColor.h"
#include "third_party/skia/include/core/SkPath.h"
#include "ui/gfx/geometry/insets.h"
#include "ui/gfx/geometry/point.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/rect_f.h"
#include "ui/gfx/geometry/size.h"
#include "venetium_symbian/shell/vs_app.h"


namespace gfx {
class FontList;
class RenderText;
}  // namespace gfx

namespace venetium {

using Action = std::function<void()>;

// Pixels of so many points.
int P(float points);
float PointScale();
// The word on the button that takes a row out of a list.
void SetEraseWord(const std::u16string& word);
void SetPointScale(float scale);

// |action| so much later, on this thread.
void Later(int ms, Action action);
double NowSeconds();  // since 1970

struct Font {
  float size;  // points
  bool bold = false;
};
enum class Align { kLeft, kCenter, kRight };
enum class Elide { kTail, kFade, kMiddle, kHead };

// |color| with so much of its alpha (0 to 1).
SkColor WithAlpha(SkColor color, float alpha);
constexpr SkColor Rgb(int rgb) {
  return 0xff000000u | static_cast<SkColor>(rgb);
}

const gfx::FontList& FontListOf(Font font);
int TextWidth(const std::u16string& text, Font font);
// |font|, or so much smaller (not below |least|) that |text| has room.
Font Fitting(const std::u16string& text, Font font, int width, float least);
// The height of |text| in lines of |width|.
int TextHeight(const std::u16string& text, Font font, int width);

// What a view draws with, from its own upper left corner.
class Painter {
 public:
  explicit Painter(SkCanvas* canvas) : canvas_(canvas) {}
  SkCanvas* canvas() { return canvas_; }

  void Fill(const gfx::Rect& rect, SkColor color);
  // From |top| to |bottom|, downwards.
  void Gradient(const gfx::Rect& rect, SkColor top, SkColor bottom);
  void Round(const gfx::RectF& rect, float radius, SkColor color);
  void Path(const SkPath& path, SkColor color);
  void Stroke(const SkPath& path, SkColor color, float width);
  // One line in the middle of |box|'s height.
  void Text(const std::u16string& text, Font font, SkColor color, const gfx::Rect& box, Align align = Align::kLeft,
            Elide elide = Elide::kTail);
  // One line of which the letters from |from| to |to| have a look of their own.
  void Marked(const std::u16string& text, Font font, SkColor color, size_t from, size_t to, Font mark, SkColor mark_color,
              const gfx::Rect& box);
  // Lines, from |box|'s top on.
  void Lines(const std::u16string& text, Font font, SkColor color, const gfx::Rect& box, Align align = Align::kLeft);
  void Image(const SkBitmap& image, const gfx::Rect& to, float alpha = 1);
  void Image(const SkBitmap& image, const gfx::RectF& from, const gfx::Rect& to, float alpha = 1);
  // Until the end of its scope.
  class Clip {
   public:
    Clip(Painter& painter, const gfx::RectF& rect, float radius = 0);
    Clip(Painter& painter, const SkPath& path);
    ~Clip();

   private:
    raw_ptr<SkCanvas> canvas_;
  };

 private:
  raw_ptr<SkCanvas> canvas_;
};

class Root;
class Scroller;

// What lies over the page until it is done with: the phone's Back key closes it.
class Overlay {
 public:
  virtual ~Overlay() = default;
  virtual void GoBack() = 0;
  // A context menu's number, or 0.
  virtual int ContextMenuNumber() const { return 0; }
  // A question's answer by its number.
  virtual void Choose(size_t index) {}
  // A button of it by its words. (For trying things.)
  virtual bool Press(const std::u16string& words) { return false; }
};

class View {
 public:
  View();
  View(const View&) = delete;
  View& operator=(const View&) = delete;
  virtual ~View();

  // The tree. A view owns those in it; the last is in front.
  template <class T>
  T* Add(std::unique_ptr<T> view) {
    T* raw = view.get();
    Insert(std::move(view), children_.size());
    return raw;
  }
  template <class T, class... Args>
  T* Make(Args&&... args) {
    return Add(std::make_unique<T>(std::forward<Args>(args)...));
  }
  void Insert(std::unique_ptr<View> view, size_t at);
  std::unique_ptr<View> Take(View* view);
  void RemoveAll();
  // Out of its parent and gone, once nobody up the stack needs it.
  void Discard();
  View* parent() const { return parent_; }
  const std::vector<std::unique_ptr<View>>& children() const { return children_; }

  void SetFrame(const gfx::Rect& frame);
  // To another place, of which the picture is told otherwise (Root::Shift).
  void MoveQuietly(const gfx::Point& origin) { frame_.set_origin(origin); }
  const gfx::Rect& frame() const { return frame_; }
  gfx::Rect bounds() const { return gfx::Rect(frame_.size()); }
  int width() const { return frame_.width(); }
  int height() const { return frame_.height(); }
  gfx::Point OriginInWindow() const;

  void SetHidden(bool hidden);
  bool hidden() const { return hidden_; }
  void SetAlpha(float alpha);
  float alpha() const { return alpha_; }
  // It covers all of its frame.
  void set_opaque(bool opaque) { opaque_ = opaque; }
  bool IsOpaque() const { return opaque_ && alpha_ >= 1; }
  // Seen so much lower than its frame, without being drawn anew (only for those
  // right in the window).
  void SetSlide(int slide);
  int slide() const { return slide_; }

  void Redraw() { Redraw(bounds()); }
  void Redraw(const gfx::Rect& part);
  void LayoutNow() { Layout(); }

  virtual void Layout() {}
  virtual void Draw(Painter& painter) {}

  // Touches, where they are in the view. One that takes the first has the rest,
  // unless a list around it begins to scroll.
  virtual bool TouchDown(const gfx::Point& at) { return false; }
  virtual void TouchMoved(const gfx::Point& at) {}
  virtual void TouchUp(const gfx::Point& at) {}
  virtual void TouchCancelled() {}
  // The finger rests. True: the touch ends with this.
  virtual bool LongPress(const gfx::Point& at) { return false; }
  // Whether a touch there is for this view or what is in it.
  virtual bool Contains(const gfx::Point& at) const { return bounds().Contains(at); }
  virtual Scroller* AsScroller() { return nullptr; }
  virtual Overlay* AsOverlay() { return nullptr; }
  // Of a list: as if its row with these words was tapped. (For trying things.)
  virtual bool TapRow(const std::u16string& words) { return false; }

 protected:
  friend class Root;
  void DrawAll(Painter& painter, const gfx::Rect& part);

 private:
  raw_ptr<View> parent_ = nullptr;
  std::vector<std::unique_ptr<View>> children_;
  gfx::Rect frame_;
  float alpha_ = 1;
  int slide_ = 0;
  bool hidden_ = false, opaque_ = false;
};

// Runs |step| with 0 to 1, slower towards the end, then |done|.
class Animation {
 public:
  Animation();
  ~Animation();
  void Run(int ms, std::function<void(float)> step, Action done = {});
  void Stop();    // where it is
  void Finish();  // at its end
  bool running() const { return timer_.IsRunning(); }

 private:
  void Tick();
  base::RepeatingTimer timer_;
  base::TimeTicks began_;
  int ms_ = 0;
  std::function<void(float)> step_;
  Action done_;
};

// Something to tap.
class Button : public View {
 public:
  Button();
  ~Button() override;
  Action on_tap;
  Action on_hold;
  void SetEnabled(bool enabled);
  bool enabled() const { return enabled_; }
  bool pressed() const { return pressed_; }

  bool TouchDown(const gfx::Point& at) override;
  void TouchMoved(const gfx::Point& at) override;
  void TouchUp(const gfx::Point& at) override;
  void TouchCancelled() override;
  bool LongPress(const gfx::Point& at) override;

 private:
  void SetPressed(bool pressed);
  bool enabled_ = true, pressed_ = false, down_ = false;
};

// Words.
class Label : public View {
 public:
  Label(Font font, SkColor color, Align align = Align::kLeft);
  ~Label() override;
  void SetText(const std::u16string& text);
  void SetColor(SkColor color);
  void set_lines(bool lines) { lines_ = lines; }
  const std::u16string& text() const { return text_; }
  void Draw(Painter& painter) override;

 private:
  Font font_;
  SkColor color_;
  Align align_;
  bool lines_ = false;
  std::u16string text_;
};

// A view over more than its height: |content| in it moves.
class Scroller : public View {
 public:
  Scroller();
  ~Scroller() override;
  View* content() { return content_; }
  // How high all of it is.
  void SetContentHeight(int height);
  int offset() const { return offset_; }
  void ScrollTo(int offset);
  int MostOffset() const;
  // Every move, by hand or by itself.
  Action on_scroll;
  void FlashBar();
  // What lies behind the content is of one colour (so that all of it can be moved).
  void set_plain_ground(bool plain) { plain_ground_ = plain; }
  // But for so much at its foot (the round corners of a card).
  void set_foot(int foot) { foot_ = foot; }
  Scroller* AsScroller() override { return this; }
  void Layout() override;

  // The finger's, from Root.
  bool CanDrag() const { return MostOffset() > 0; }
  void DragBegan();
  void DragBy(int dy);
  void DragEnded(float velocity);  // pixels a second
  bool StopMoving();               // true: it was moving

 private:
  class Bar;
  void Tick();
  raw_ptr<View> content_;
  raw_ptr<Bar> bar_;
  int content_height_ = 0;
  int offset_ = 0;
  bool plain_ground_ = true;
  int foot_ = 0;
  double at_ = 0;
  float velocity_ = 0;
  base::TimeTicks last_;
  base::RepeatingTimer timer_;
  base::OneShotTimer bar_timer_;
};

// Rows of a list, drawn when seen. A row is what its functions make of it.
struct Row {
  Row();
  Row(Row&&);
  Row& operator=(Row&&);
  ~Row();
  int height = 0;
  std::function<void(Painter&, const gfx::Rect&, bool pressed)> draw;
  Action tap;
  Action hold;
  Action erase;  // swiped away: asks with a button, as iOS' lists
};
class Table : public Scroller {
 public:
  Table();
  ~Table() override;
  void SetRows(std::vector<Row> rows);
  // Keeps the place.
  void Reload() { Redraw(); }
  int row_count() const { return static_cast<int>(rows_.size()); }
  gfx::Rect RowFrame(int row) const;  // in the content
  void set_background(SkColor color) { background_ = color; }
  void Layout() override;

 private:
  class Rows;
  std::vector<Row> rows_;
  std::vector<int> tops_;
  SkColor background_ = SK_ColorTRANSPARENT;
  raw_ptr<Rows> view_;
};

// A line of text to be typed, by the phone's own editor, which is not seen (vs_field.cc).
class Field : public View {
 public:
  Field(Font font, SkColor color, SkColor ground);
  ~Field() override;
  std::u16string text;
  std::u16string placeholder;
  SkColor placeholder_color = SK_ColorGRAY;
  bool address = false;  // no capitals, no words offered
  bool secret = false;
  bool lines = false;    // of many lines
  Action on_change;
  Action on_enter;
  Action on_end;  // the keyboard was put away
  void SetColors(SkColor color, SkColor ground);
  void Begin(bool select_all);
  void End();
  bool editing() const;
  void TypeMore(const std::u16string& more);  // at the caret
  void SetText(const std::u16string& text);

  void Layout() override;
  void Draw(Painter& painter) override;
  bool TouchDown(const gfx::Point& at) override;
  void TouchMoved(const gfx::Point& at) override;
  void TouchUp(const gfx::Point& at) override;
  void TouchCancelled() override;
  bool LongPress(const gfx::Point& at) override;

  // From the program (Root): the text, and what of it is chosen, up to the caret.
  void Edited(const std::u16string& text, int anchor, int caret);
  void ChosenByKeys(int anchor, int caret);
  void Entered();
  void Ended();
  // A finger comes, anywhere in the window.
  void TouchBegins(const gfx::Point& at);

 private:
  // What a finger moves: the caret, an end of what is chosen, the text itself.
  enum class Grip { kNone, kCaret, kEnd, kText };
  void Tell(bool begin, bool select_all);
  void Leave();
  void SetChosen(int anchor, int caret);
  void TellChosen();
  void Blink();
  gfx::RenderText& Shaped();
  gfx::Rect PlaceOf(int index);
  int IndexAt(const gfx::Point& at);
  void ShowPlace(int index);
  void SetScroll(int scroll);
  void DragTo();
  void ChooseWord(int index);
  void ShowMenu();
  void HideMenu();
  void Cut();
  void Copy();
  void Paste();
  void ChooseHere();
  void ChooseAll();

  Font font_;
  SkColor color_, ground_;
  int anchor_ = 0, caret_ = 0;
  int scroll_ = 0, whole_ = 0;
  bool caret_seen_ = true;
  base::RepeatingTimer blink_timer_, edge_timer_;
  std::unique_ptr<gfx::RenderText> shaped_;
  std::u16string shaped_text_;
  int shaped_width_ = 0;
  Grip grip_ = Grip::kNone;
  bool moved_ = false, had_menu_ = false;
  gfx::Point began_, last_, tapped_at_;
  gfx::Vector2d hold_;
  base::TimeTicks tapped_;
  raw_ptr<View> menu_ = nullptr;
};

class Root {
 public:
  static Root& Get();

  View* window() { return window_.get(); }
  void SetSize(const gfx::Size& size);
  const gfx::Size& size() const { return size_; }
  // Where the page is; empty: it is not seen.
  void SetPage(const gfx::Rect& page);
  const gfx::Rect& page() const { return page_; }
  void Invalidate(const gfx::Rect& part);
  // What is drawn in |area| goes |dy| lower, and what comes into it is drawn. False:
  // something lies over |view|, whose place that is: all is to be drawn anew.
  bool Shift(View* view, const gfx::Rect& area, int dy);
  void PlacesChanged();

  // True: it was the interface's.
  bool Touch(int phase, const gfx::Point& at);
  void CancelTouch();
  void EndDrag();
  bool HasTouch() const { return down_; }
  // Anything of the interface at |at|?
  bool Covers(const gfx::Point& at);

  // The field with the keyboard.
  Field* field() { return field_; }
  void SetField(Field* field) { field_ = field; }
  // How much of the screen's foot the keyboard has.
  int keyboard() const { return keyboard_; }
  void SetKeyboard(int height);
  Action on_keyboard;
  // Where neither the page nor the interface is.
  SkColor ground = SK_ColorWHITE;
  // Before anything of the interface is touched.
  std::function<void(const gfx::Point&)> on_touch;

  // Draws now what is to be drawn.
  void Paint();
  void Forget(View* view);

 private:
  friend class base::NoDestructor<Root>;
  Root();
  ~Root();
  void Schedule();
  bool MakePicture();
  void KeepRows(int rows);
  View* HitTest(View* view, const gfx::Point& at, gfx::Point* inside);
  gfx::Point In(View* view, const gfx::Point& at);
  void Hold();
  void PressNow();

  std::unique_ptr<View> window_;
  gfx::Size size_;
  gfx::Rect page_;
  std::vector<gfx::Rect> dirty_;
  gfx::Rect shift_area_;  // to be done with the next picture
  int shift_ = 0;
  bool scheduled_ = false, places_changed_ = false;
  base::TimeTicks painted_;
  SkBitmap picture_;
  int rows_kept_ = 0;
  base::OneShotTimer drop_timer_;

  raw_ptr<Field> field_ = nullptr;
  int keyboard_ = 0;

  bool down_ = false;
  bool to_press_ = false;
  bool dragging_ = false;
  gfx::Point began_at_, last_at_;
  base::TimeTicks last_time_;
  float velocity_ = 0;
  raw_ptr<View> pressed_ = nullptr;
  raw_ptr<Scroller> scroller_ = nullptr;
  base::OneShotTimer hold_timer_, press_timer_;
};

}  // namespace venetium

#endif  // VENETIUM_SYMBIAN_SHELL_VS_UI_H_
