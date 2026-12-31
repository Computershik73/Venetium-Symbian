// Copyright 2026 The Venetium-symbian Authors. GPL-3.0 (see LICENSE).
//
// A line, or lines, of text to be typed. The phone's own editor has the text and the
// keyboards, but is not seen: its caret and its choosing by a finger do not come up over a
// picture that the graphics chip draws. So what is seen and touched is drawn here, and
// both tell each other of each change (vs_app.h, VS_APP_edit_choose, VS_DO_EDITED).

#include <vs_host.h>

#include <algorithm>
#include <optional>

#include "base/functional/bind.h"
#include "base/strings/utf_string_conversions.h"
#include "cc/paint/skia_paint_canvas.h"
#include "third_party/icu/source/common/unicode/uchar.h"
#include "ui/gfx/canvas.h"
#include "ui/gfx/render_text.h"
#include "venetium_symbian/shell/vs_browser.h"
#include "venetium_symbian/shell/vs_look.h"
#include "venetium_symbian/shell/vs_strings.h"
#include "venetium_symbian/shell/vs_ui.h"

extern "C" long vs_syscall(long n, long a, long b, long c, long d, long e, long f);

namespace venetium {

namespace {

constexpr int kBlinkMs = 530;
constexpr int kTwiceMs = 350;  // a second tap within that chooses a word
constexpr float kNear = 18;    // so near a handle a finger means it
constexpr float kBall = 3.5;
constexpr size_t kMostLetters = 2100;  // (the phone's editor takes 2000)

// What can be done with the text, on a small dark plate by the field. It lets everything
// around it be touched.
class EditMenu : public View {
 public:
  using Commands = std::vector<std::pair<std::u16string, Action>>;

  EditMenu(Commands commands, int room) {
    // (As small as it has to be for the first three.)
    Font font = {14, true};
    int beside = P(18);
    for (; font.size > 10; font.size -= 1, beside = P(12)) {
      int all = 0;
      for (size_t i = 0; i < std::min<size_t>(3, commands.size()); ++i) {
        all += TextWidth(commands[i].first, font) + beside;
      }
      if (all <= room) {
        break;
      }
    }
    int width = 0;
    for (auto& [words, action] : commands) {
      const int own = TextWidth(words, font) + beside;
      // (What has no room is the last, and the least.)
      if (width + own > room) {
        break;
      }
      Word* word = Make<Word>(words, font);
      word->on_tap = std::move(action);
      word->SetFrame(gfx::Rect(width, 0, own, P(kHigh)));
      width += own;
    }
    size_ = gfx::Size(width, P(kHigh) + P(kArrow));
  }
  // Below |about|, or above it in the lower half of what is over the keyboard; its arrow at |x|.
  void Place(const gfx::Rect& about, int x, int bottom) {
    const int most = Root::Get().size().width() - size_.width() - P(3);
    const int left = std::clamp(x - size_.width() / 2, P(3), std::max(P(3), most));
    below_ = about.y() < size_.height() || about.CenterPoint().y() < bottom / 2;
    arrow_ = std::clamp(x - left, P(12), std::max(P(12), size_.width() - P(12)));
    SetFrame(gfx::Rect(gfx::Point(left, below_ ? about.bottom() : about.y() - size_.height()), size_));
    for (const auto& word : children()) {
      word->SetFrame(gfx::Rect(gfx::Point(word->frame().x(), below_ ? P(kArrow) : 0), word->frame().size()));
    }
  }
  void Draw(Painter& painter) override {
    const gfx::Rect plate(0, below_ ? P(kArrow) : 0, width(), P(kHigh));
    painter.Round(gfx::RectF(plate), P(6), kGround);
    const float tip = below_ ? 0 : height(), base = below_ ? plate.y() + 1 : plate.bottom() - 1;
    painter.Path(SkPath::Polygon({{{static_cast<float>(arrow_ - P(8)), base}, {static_cast<float>(arrow_), tip},
                                   {static_cast<float>(arrow_ + P(8)), base}}}, true), kGround);
  }
  bool TouchDown(const gfx::Point& at) override { return true; }

 private:
  static constexpr float kHigh = 36, kArrow = 8;
  static constexpr SkColor kGround = Rgb(0x262626);
  class Word : public Button {
   public:
    Word(const std::u16string& words, Font font) : words_(words), font_(font) {}
    void Draw(Painter& painter) override {
      if (pressed()) {
        painter.Round(gfx::RectF(bounds()), P(6), Colors().accent);
      }
      if (frame().x() > 0) {
        painter.Fill(gfx::Rect(0, P(5), 1, height() - P(10)), Rgb(0x666666));
      }
      painter.Text(words_, font_, SK_ColorWHITE, bounds(), Align::kCenter);
    }

   private:
    std::u16string words_;
    Font font_;
  };
  gfx::Size size_;
  int arrow_ = 0;
  bool below_ = true;
};

bool OfWord(char16_t c) {
  return u_isalnum(c) || c == '_' || U16_IS_SURROGATE(c);
}

}  // namespace

Field::Field(Font font, SkColor color, SkColor ground) : font_(font), color_(color), ground_(ground) {}

Field::~Field() {
  if (editing()) {
    HideMenu();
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

// ---- its beginning and end -------------------------------------------------------------------------------------------

void Field::Begin(bool select_all) {
  Field* before = Root::Get().field();
  if (before && before != this) {
    before->Ended();
  }
  Root::Get().SetField(this);
  Tell(true, select_all);
  scroll_ = 0;
  // (Of all of a long address the beginning is seen.)
  SetChosen(text.size(), select_all ? 0 : text.size());
}

void Field::Leave() {
  HideMenu();
  blink_timer_.Stop();
  edge_timer_.Stop();
  grip_ = Grip::kNone;
  scroll_ = 0;
  Root::Get().SetField(nullptr);
  vs_syscall(VS_APP_edit, 0, 0, 0, 0, 0, 0);
  Redraw();
}

void Field::End() {
  if (editing()) {
    Leave();
  }
}

void Field::Ended() {
  if (editing()) {
    Leave();
    if (on_end) {
      on_end();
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
    HideMenu();
    Tell(true, false);
    SetChosen(text.size(), text.size());
  }
}

void Field::Edited(const std::u16string& new_text, int anchor, int caret) {
  const bool changed = new_text != text;
  if (changed) {
    text = new_text;
    HideMenu();
  }
  SetChosen(anchor, caret);
  if (changed && on_change) {
    on_change();
  }
}

void Field::ChosenByKeys(int anchor, int caret) {
  // (Not under a finger that chooses.)
  if (grip_ == Grip::kNone || !moved_) {
    HideMenu();
    SetChosen(anchor, caret);
  }
}

void Field::SetChosen(int anchor, int caret) {
  const int most = static_cast<int>(text.size());
  anchor_ = std::clamp(anchor, 0, most);
  caret_ = std::clamp(caret, 0, most);
  caret_seen_ = true;
  if (anchor_ == caret_) {
    blink_timer_.Start(FROM_HERE, base::Milliseconds(kBlinkMs), base::BindRepeating(&Field::Blink, base::Unretained(this)));
  } else {
    blink_timer_.Stop();
  }
  ShowPlace(caret_);
  Redraw();
}

void Field::TellChosen() {
  // (A keyboard that was put away comes again.)
  vs_syscall(VS_APP_edit_choose, anchor_, caret_, Root::Get().keyboard() == 0, 0, 0, 0);
}

void Field::Blink() {
  caret_seen_ = !caret_seen_;
  gfx::Rect at = PlaceOf(caret_);
  at.Outset(P(2));
  Redraw(at);
}

// ---- where its letters are ---------------------------------------------------------------------------------------------

gfx::RenderText& Field::Shaped() {
  std::u16string shown = secret ? std::u16string(text.size(), 0x2022) : text.substr(0, kMostLetters);
  if (!shaped_ || shown != shaped_text_ || shaped_width_ != width()) {
    shaped_text_ = shown;
    shaped_width_ = width();
    shaped_ = gfx::RenderText::CreateRenderText();
    shaped_->SetFontList(FontListOf(font_));
    shaped_->SetHorizontalAlignment(gfx::ALIGN_LEFT);
    shaped_->SetVerticalAlignment(gfx::ALIGN_TOP);
    shaped_->SetCursorEnabled(false);
    if (lines) {
      shaped_->SetMultiline(true);
      shaped_->SetWordWrapBehavior(gfx::WRAP_LONG_WORDS);
      shaped_->SetDisplayRect(gfx::Rect(0, 0, std::max(1, width()), 100000));
    } else {
      shaped_->SetElideBehavior(gfx::NO_ELIDE);
    }
    shaped_->SetText(shown);
  }
  const gfx::Size size = shaped_->GetStringSize();
  whole_ = lines ? size.height() + P(2) : size.width() + P(2);
  if (lines) {
    shaped_->SetDisplayRect(gfx::Rect(0, -scroll_, std::max(1, width()), std::max(size.height(), 1)));
  } else {
    shaped_->SetDisplayRect(gfx::Rect(-scroll_, (height() - size.height()) / 2, size.width() + P(20), std::max(size.height(), 1)));
  }
  return *shaped_;
}

gfx::Rect Field::PlaceOf(int index) {
  gfx::RenderText& shaped = Shaped();
  const size_t at = std::min(static_cast<size_t>(index), shaped_text_.size());
  gfx::Rect place = shaped.GetCursorBounds(gfx::SelectionModel(at, gfx::CURSOR_BACKWARD), true);
  if (place.height() <= 0) {
    place.set_height(P(font_.size * 1.2f));
    place.set_y(lines ? 0 : (height() - place.height()) / 2);
  }
  place.set_width(std::max(2, P(1.5)));
  return place;
}

int Field::IndexAt(const gfx::Point& at) {
  gfx::RenderText& shaped = Shaped();
  const gfx::Rect all = shaped.display_rect();
  const gfx::Point in(std::max(at.x(), all.x()), std::clamp(at.y(), all.y(), std::max(all.y(), all.bottom() - 1)));
  return static_cast<int>(std::min(shaped.FindCursorPosition(in).caret_pos(), shaped_text_.size()));
}

// Moves the text so far that |index| is seen, and a little beside it.
void Field::ShowPlace(int index) {
  const gfx::Rect place = PlaceOf(index);
  const int seen = lines ? height() : width();
  const int from = (lines ? place.y() : place.x()) + scroll_, to = (lines ? place.bottom() : place.right()) + scroll_;
  const int beside = lines ? 0 : std::min(P(14), seen / 4);
  int scroll = scroll_;
  if (from - beside < scroll) {
    scroll = from - beside;
  } else if (to + beside > scroll + seen) {
    scroll = to + beside - seen;
  }
  SetScroll(scroll);
}

void Field::SetScroll(int scroll) {
  scroll = std::clamp(scroll, 0, std::max(0, whole_ - (lines ? height() : width())));
  if (scroll != scroll_) {
    scroll_ = scroll;
    Redraw();
  }
}

void Field::Layout() {
  if (editing()) {
    HideMenu();
    Tell(false, false);
    ShowPlace(caret_);
  }
}

void Field::Draw(Painter& painter) {
  if (!editing()) {
    if (text.empty()) {
      painter.Text(placeholder, font_, placeholder_color, bounds());
    } else if (lines) {
      painter.Lines(text, font_, color_, bounds());
    } else if (secret) {
      painter.Text(std::u16string(text.size(), 0x2022), font_, color_, bounds());
    } else {
      painter.Text(text, font_, color_, bounds(), Align::kLeft, Elide::kFade);
    }
    return;
  }
  const SkColor accent = Colors().accent;
  Painter::Clip clip(painter, gfx::RectF(bounds()));
  gfx::RenderText& shaped = Shaped();
  const bool some = anchor_ != caret_;
  if (some) {
    const size_t most = shaped_text_.size();
    const gfx::Range range(std::min<size_t>(std::min(anchor_, caret_), most), std::min<size_t>(std::max(anchor_, caret_), most));
    for (const gfx::Rect& part : shaped.GetSubstringBounds(range)) {
      painter.Fill(part, WithAlpha(accent, 0.3f));
    }
  }
  if (text.empty()) {
    painter.Text(placeholder, font_, placeholder_color, bounds());
  } else {
    shaped.SetColor(color_);
    cc::SkiaPaintCanvas paint(painter.canvas());
    gfx::Canvas canvas(&paint, 1.f);
    shaped.Draw(&canvas);
  }
  if (!some) {
    if (caret_seen_) {
      painter.Fill(PlaceOf(caret_), accent);
    }
    return;
  }
  // A line at each end, a ball above the first and one below the last.
  const float ball = P(kBall);
  for (const bool first : {true, false}) {
    const gfx::Rect place = PlaceOf(first ? std::min(anchor_, caret_) : std::max(anchor_, caret_));
    painter.Fill(place, accent);
    const float x = place.x() + place.width() / 2.f;
    const float y = first ? std::max<float>(ball, place.y()) : std::min<float>(height() - ball, place.bottom());
    painter.Round(gfx::RectF(x - ball, y - ball, 2 * ball, 2 * ball), ball, accent);
  }
}

// ---- fingers ---------------------------------------------------------------------------------------------------------------

void Field::TouchBegins(const gfx::Point& at) {
  had_menu_ = menu_ != nullptr;
  if (menu_ && !menu_->frame().Contains(at)) {
    HideMenu();
  }
}

bool Field::TouchDown(const gfx::Point& at) {
  grip_ = Grip::kNone;
  moved_ = false;
  began_ = last_ = at;
  if (!editing()) {
    return true;
  }
  // From the finger to what it holds: that does not jump under it.
  auto from = [&](int index) { return PlaceOf(index).CenterPoint() - at; };
  auto close = [](const gfx::Vector2d& way) { return std::max(std::abs(way.x()), std::abs(way.y())) <= P(kNear); };
  if (anchor_ != caret_) {
    const gfx::Vector2d to_caret = from(caret_), to_anchor = from(anchor_);
    const bool anchor_nearer = to_anchor.LengthSquared() < to_caret.LengthSquared();
    if (close(anchor_nearer ? to_anchor : to_caret)) {
      if (anchor_nearer) {
        std::swap(anchor_, caret_);
      }
      grip_ = Grip::kEnd;
      hold_ = anchor_nearer ? to_anchor : to_caret;
    } else {
      grip_ = Grip::kText;
    }
  } else {
    grip_ = Grip::kCaret;
    hold_ = from(caret_);
    if (!close(hold_)) {
      hold_ = gfx::Vector2d();
    }
  }
  return true;
}

void Field::TouchMoved(const gfx::Point& at) {
  if (grip_ == Grip::kNone) {
    return;
  }
  const gfx::Vector2d all = at - began_;
  if (!moved_ && std::max(std::abs(all.x()), std::abs(all.y())) < P(6)) {
    return;
  }
  const gfx::Vector2d step = at - last_;
  moved_ = true;
  last_ = at;
  if (grip_ == Grip::kText) {
    SetScroll(scroll_ - (lines ? step.y() : step.x()));
    return;
  }
  DragTo();
}

// What the finger holds is where the finger is; at an edge the text goes on by itself.
void Field::DragTo() {
  gfx::Point at = last_ + hold_;
  const int edge = P(10);
  int way = 0;
  if (lines) {
    way = at.y() < 0 ? -1 : at.y() > height() ? 1 : 0;
    at.set_y(std::clamp(at.y(), 0, std::max(0, height() - 1)));
  } else {
    way = at.x() < edge ? -1 : at.x() > width() - edge ? 1 : 0;
    at.set_x(std::clamp(at.x(), 0, std::max(0, width() - 1)));
    at.set_y(height() / 2);
  }
  const int index = IndexAt(at);
  // (Of what is chosen one letter stays.)
  if (index != caret_ && (grip_ == Grip::kCaret || index != anchor_)) {
    SetChosen(grip_ == Grip::kCaret ? index : anchor_, index);
  }
  if (!way) {
    edge_timer_.Stop();
  } else if (!edge_timer_.IsRunning()) {
    edge_timer_.Start(FROM_HERE, base::Milliseconds(70), base::BindRepeating(&Field::DragTo, base::Unretained(this)));
  }
}

void Field::TouchUp(const gfx::Point& at) {
  edge_timer_.Stop();
  if (!editing()) {
    if (bounds().Contains(at)) {
      Begin(false);
      SetChosen(IndexAt(at), IndexAt(at));
      TellChosen();
    }
    return;
  }
  const Grip grip = std::exchange(grip_, Grip::kNone);
  if (grip == Grip::kNone) {
    return;
  }
  if (moved_) {
    if (grip != Grip::kText) {
      TellChosen();
    }
    if (anchor_ != caret_) {
      ShowMenu();
    }
    return;
  }
  const base::TimeTicks now = base::TimeTicks::Now();
  const bool twice = now - tapped_ < base::Milliseconds(kTwiceMs) && std::abs(at.x() - tapped_at_.x()) < P(kNear);
  tapped_ = twice ? base::TimeTicks() : now;
  tapped_at_ = at;
  if (twice && !text.empty()) {
    ChooseWord(IndexAt(at));
    return;
  }
  const int index = IndexAt(at), before = caret_;
  const bool some = anchor_ != caret_;
  SetChosen(index, index);
  TellChosen();
  // Once more where the caret is: what can be done there.
  if (!some && !had_menu_ && std::abs(index - before) <= 1) {
    ShowMenu();
  }
}

void Field::TouchCancelled() {
  edge_timer_.Stop();
  if (std::exchange(grip_, Grip::kNone) != Grip::kNone && moved_) {
    TellChosen();
  }
}

bool Field::LongPress(const gfx::Point& at) {
  if (!editing() || moved_) {
    return false;
  }
  grip_ = Grip::kNone;
  const int index = IndexAt(at);
  if (text.empty() || (anchor_ != caret_ && index >= std::min(anchor_, caret_) && index <= std::max(anchor_, caret_))) {
    ShowMenu();
  } else {
    ChooseWord(index);
  }
  return true;
}

void Field::ChooseWord(int index) {
  int from = std::min(index, static_cast<int>(text.size())), to = from;
  if (secret) {
    from = 0;
    to = static_cast<int>(text.size());
  } else {
    while (from > 0 && OfWord(text[from - 1])) {
      --from;
    }
    while (to < static_cast<int>(text.size()) && OfWord(text[to])) {
      ++to;
    }
    if (from == to) {
      from > 0 ? --from : ++to;
      to = std::min(to, static_cast<int>(text.size()));
    }
  }
  SetChosen(from, to);
  TellChosen();
  ShowMenu();
}

// ---- its menu ---------------------------------------------------------------------------------------------------------------

void Field::HideMenu() {
  if (View* menu = menu_) {
    menu_ = nullptr;
    menu->Discard();
  }
}

void Field::ShowMenu() {
  HideMenu();
  EditMenu::Commands commands;
  auto add = [&](const std::u16string& words, void (Field::*action)()) {
    commands.emplace_back(words, [this, action] {
      HideMenu();
      (this->*action)();
    });
  };
  const bool some = anchor_ != caret_;
  if (some && !secret) {
    add(L("Cut"), &Field::Cut);
    add(L("Copy"), &Field::Copy);
  }
  add(L("Paste"), &Field::Paste);
  if (!some && !text.empty()) {
    add(L("Select"), &Field::ChooseHere);
  }
  if (!text.empty() && static_cast<size_t>(std::abs(anchor_ - caret_)) < text.size()) {
    add(L("Select all"), &Field::ChooseAll);
  }
  Root& root = Root::Get();
  EditMenu* menu = root.window()->Make<EditMenu>(std::move(commands), root.size().width() - P(6));
  const gfx::Point origin = OriginInWindow();
  const int x = std::clamp((PlaceOf(anchor_).x() + PlaceOf(caret_).x()) / 2, 0, width());
  menu->Place(gfx::Rect(origin, frame().size()), origin.x() + x, root.size().height() - root.keyboard());
  menu_ = menu;
}

void Field::Copy() {
  CopyText(base::UTF16ToUTF8(text.substr(std::min(anchor_, caret_), std::abs(anchor_ - caret_))));
}

void Field::Cut() {
  Copy();
  TypeMore(std::u16string());
}

void Field::Paste() {
  vs_syscall(VS_APP_edit_paste, 0, 0, 0, 0, 0, 0);
}

void Field::ChooseHere() {
  ChooseWord(caret_);
}

void Field::ChooseAll() {
  SetChosen(0, static_cast<int>(text.size()));
  TellChosen();
  ShowMenu();
}

}  // namespace venetium
