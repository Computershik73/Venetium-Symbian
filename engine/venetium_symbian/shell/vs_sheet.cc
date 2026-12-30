// Copyright 2026 The Venetium-symbian Authors. GPL-3.0 (see LICENSE).

#include "venetium_symbian/shell/vs_sheet.h"

#include <algorithm>
#include <utility>

#include "third_party/skia/include/core/SkPathBuilder.h"
#include "venetium_symbian/shell/vs_browser.h"
#include "venetium_symbian/shell/vs_strings.h"

namespace venetium {

namespace {

constexpr float kBar = 44;

}  // namespace

// ---- the bar ------------------------------------------------------------------------------------------------

// A button of the bar: with a point at its left where it leads back.
class Sheet::BarWord : public Button {
 public:
  void Set(const std::u16string& word, bool strong, bool back) {
    if (word != word_ || strong != strong_ || back != back_) {
      word_ = word;
      strong_ = strong;
      back_ = back;
      Redraw();
    }
    SetHidden(word.empty());
  }
  const std::u16string& word() const { return word_; }
  int Wanted() const { return std::min(P(120), TextWidth(word_, {13, true}) + P(back_ ? 26 : 20)); }
  void Draw(Painter& painter) override {
    const float s = PointScale(), r = 4.5f * s, h = height(), w = width();
    auto outline = [&](float inset) {
      const float l = inset, t = inset, b = h - inset, e = w - inset;
      if (!back_) {
        return SkPath::RRect(SkRect::MakeLTRB(l, t, e, b), r - inset, r - inset);
      }
      const float point = 11 * s;
      SkPathBuilder path;
      path.moveTo(l, h / 2).lineTo(point, t).lineTo(e - r, t);
      path.arcTo(SkRect::MakeLTRB(e - 2 * r, t, e, t + 2 * r), -90, 90, false);
      path.lineTo(e, b - r);
      path.arcTo(SkRect::MakeLTRB(e - 2 * r, b - 2 * r, e, b), 0, 90, false);
      path.lineTo(point, b).close();
      return path.detach();
    };
    painter.Path(outline(0), SkColorSetA(SK_ColorBLACK, 200));
    {
      Painter::Clip clip(painter, outline(1));
      SkColor top = Rgb(0x5c5c5c), bottom = Rgb(0x141414);
      if (strong_) {
        top = Rgb(0x7ea1e8);
        bottom = Rgb(0x1d50cf);
      }
      if (pressed()) {
        top = strong_ ? Rgb(0x3b64b8) : Rgb(0x2a2a2a);
        bottom = strong_ ? Rgb(0x10379c) : Rgb(0x050505);
      }
      painter.Gradient(bounds(), top, bottom);
    }
    gfx::Rect box = bounds();
    box.Inset(gfx::Insets::TLBR(0, P(back_ ? 14 : 6), 0, P(6)));
    painter.Text(word_, {13, true}, enabled() ? SK_ColorWHITE : Rgb(0x8a8a8a), box, Align::kCenter);
  }

 private:
  std::u16string word_;
  bool strong_ = false, back_ = false;
};

// ---- the sheet ----------------------------------------------------------------------------------------------------

Sheet::Sheet() {
  set_opaque(true);
  left_ = Make<BarWord>();
  right_ = Make<BarWord>();
}

Sheet::~Sheet() = default;

// static
Sheet* Sheet::Open(const std::u16string& title, std::unique_ptr<View> page, const std::u16string& leave,
                   bool leave_at_right) {
  auto sheet = std::make_unique<Sheet>();
  Sheet* raw = sheet.get();
  raw->leave_ = leave;
  raw->leave_at_right_ = leave_at_right;
  raw->SetFrame(gfx::Rect(Root::Get().size()));
  Browser::Get().AddOverlay(std::move(sheet));
  raw->Push(title, std::move(page));
  return raw;
}

void Sheet::Push(const std::u16string& title, std::unique_ptr<View> page) {
  if (!pages_.empty()) {
    pages_.back().view->SetHidden(true);
  }
  Page next;
  next.title = title;
  next.view = Add(std::move(page));
  pages_.push_back(std::move(next));
  if (pages_.size() == 1 && leave_at_right_) {
    SetRight(leave_, [this] { Close(); }, true);
  }
  Layout();
  ShowBar();
}

void Sheet::Pop() {
  if (Field* field = Root::Get().field()) {
    field->End();
  }
  if (pages_.size() <= 1) {
    Close();
    return;
  }
  pages_.back().view->Discard();
  pages_.pop_back();
  pages_.back().view->SetHidden(false);
  // (What it says may have changed in the page that it opened.)
  if (auto* list = pages_.back().view->AsScroller()) {
    list->LayoutNow();
  }
  Layout();
  ShowBar();
}

void Sheet::Close() {
  if (Field* field = Root::Get().field()) {
    field->End();
  }
  Discard();
}

void Sheet::SetRight(const std::u16string& word, Action action, bool strong) {
  Page& page = pages_.back();
  page.right = word;
  page.right_action = std::move(action);
  page.right_strong = strong;
  ShowBar();
}

void Sheet::EnableRight(bool enabled) {
  pages_.back().right_enabled = enabled;
  ShowBar();
}

void Sheet::ShowBar() {
  const Page& page = pages_.back();
  if (pages_.size() > 1) {
    left_->Set(L("Back"), false, true);
    left_->on_tap = [this] { Pop(); };
  } else {
    left_->Set(leave_at_right_ ? std::u16string() : leave_, false, false);
    left_->on_tap = [this] { Close(); };
  }
  right_->Set(page.right, page.right_strong, false);
  right_->SetEnabled(page.right_enabled);
  right_->on_tap = page.right_action;
  const int h = P(30), y = (P(kBar) - h) / 2, side = P(5);
  left_->SetFrame(gfx::Rect(side, y, left_->Wanted(), h));
  right_->SetFrame(gfx::Rect(width() - side - right_->Wanted(), y, right_->Wanted(), h));
  Redraw(gfx::Rect(width(), P(kBar)));
}

bool Sheet::Press(const std::u16string& words) {
  for (BarWord* button : {left_.get(), right_.get()}) {
    if (!button->hidden() && button->enabled() && button->word() == words && button->on_tap) {
      Action action = button->on_tap;
      action();
      return true;
    }
  }
  return false;
}

void Sheet::Layout() {
  const int bar = P(kBar);
  if (!pages_.empty()) {
    pages_.back().view->SetFrame(gfx::Rect(0, bar, width(), std::max(0, height() - bar - Root::Get().keyboard())));
    ShowBar();
  }
}

void Sheet::Draw(Painter& painter) {
  const Palette& c = Colors();
  painter.Fill(bounds(), c.dark ? c.ground : c.menu);
  // (iOS 6's black bar.)
  const gfx::Rect bar(width(), P(kBar));
  painter.Gradient(gfx::Rect(0, 0, width(), bar.height() / 2), Rgb(0x4a4a4a), Rgb(0x1b1b1b));
  painter.Fill(gfx::Rect(0, bar.height() / 2, width(), bar.height() - bar.height() / 2), Rgb(0x050505));
  if (pages_.empty()) {
    return;
  }
  const int left = left_->hidden() ? P(6) : left_->frame().right() + P(6);
  const int right = right_->hidden() ? width() - P(6) : right_->frame().x() - P(6);
  // In the middle of the screen, or of what the buttons leave of it.
  const std::u16string& title = pages_.back().title;
  Font font = {20, true};
  font = Fitting(title, font, right - left, 13);
  const int wide = TextWidth(title, font), middle = (width() - wide) / 2;
  gfx::Rect box(left, 0, right - left, bar.height());
  if (middle >= left && middle + wide <= right) {
    box = gfx::Rect(middle, 0, wide + 2, bar.height());
  }
  painter.Text(title, font, SK_ColorWHITE, box, Align::kCenter);
}

// ---- groups ----------------------------------------------------------------------------------------------------------

namespace {

constexpr float kSide = 10, kInside = 11, kItem = 44, kRadius = 8;
constexpr Font kWords = {16}, kSmall = {13}, kHead = {16, true}, kFoot = {14};

SkColor GroundOf(const Palette& c) {
  return c.dark ? c.ground : Rgb(0xdfe1e6);
}
SkColor WordsOf(const Palette& c) {
  return c.dark ? c.secondary_text : Rgb(0x4c566c);
}

// |box| of a group: round where it begins and ends.
void DrawGroup(Painter& painter, gfx::Rect box, bool first, bool last, bool pressed) {
  const Palette& c = Colors();
  const float r = kRadius * PointScale();
  const SkColor edge = c.dark ? Rgb(0x3a3a3c) : Rgb(0xb4b6bb);
  Painter::Clip clip(painter, gfx::RectF(box));
  const int more = static_cast<int>(r) + 1;
  gfx::Rect outer = box;
  outer.Inset(gfx::Insets::TLBR(first ? 0 : -more, 0, last ? 1 : -more, 0));
  if (!c.dark && last) {
    gfx::RectF light(outer);
    light.Offset(0, 1);
    painter.Round(light, r, SK_ColorWHITE);
  }
  painter.Round(gfx::RectF(outer), r, edge);
  gfx::RectF inner(outer);
  inner.Inset(1);
  painter.Round(inner, r - 1, pressed ? c.highlight : c.menu);
  if (!last) {
    painter.Fill(gfx::Rect(box.x() + 1, box.bottom() - 1, box.width() - 2, 1), c.divider);
  }
}

void DrawChevron(Painter& painter, const gfx::Rect& box, SkColor color) {
  const float s = PointScale(), x = box.right() - 6 * s, y = box.y() + box.height() / 2.f;
  SkPathBuilder path;
  path.moveTo(x - 5 * s, y - 5 * s).lineTo(x, y).lineTo(x - 5 * s, y + 5 * s);
  painter.Stroke(path.detach(), color, 2.4f);
}

}  // namespace

Item::Item() = default;
Item::Item(const Item&) = default;
Item::~Item() = default;

GroupList::GroupList() = default;
GroupList::~GroupList() = default;

void GroupList::Fill(std::function<void(GroupList&)> fill) {
  fill_ = std::move(fill);
  Refill();
}

void GroupList::Refill() {
  if (!fill_ || width() <= 0 || refilling_) {
    return;
  }
  refilling_ = true;
  set_background(GroundOf(Colors()));
  rows_.clear();
  group_.clear();
  item_rows_.clear();
  named_.clear();
  fill_(*this);
  EndGroup();
  Row end;
  end.height = P(20);
  rows_.push_back(std::move(end));
  SetRows(std::move(rows_));
  rows_.clear();
  refilling_ = false;
}

void GroupList::Layout() {
  Scroller::Layout();
  // (Also when the sheet comes back to it.)
  Refill();
}

void GroupList::Banner(int height, std::function<void(Painter&, const gfx::Rect&)> draw) {
  Row row;
  row.height = height;
  row.draw = [draw](Painter& painter, const gfx::Rect& box, bool) { draw(painter, box); };
  rows_.push_back(std::move(row));
}

void GroupList::Header(const std::u16string& title) {
  EndGroup();
  Row row;
  if (title.empty()) {
    row.height = P(12);
  } else {
    const int lines = TextHeight(title, kHead, width() - P(2 * (kSide + 9)));
    row.height = P(16) + lines + P(7);
    row.draw = [title, lines](Painter& painter, const gfx::Rect& box, bool) {
      const Palette& c = Colors();
      gfx::Rect at(box.x() + P(kSide + 9), box.bottom() - P(7) - lines, box.width() - P(2 * (kSide + 9)), lines);
      if (!c.dark) {
        painter.Lines(title, kHead, SK_ColorWHITE, at + gfx::Vector2d(0, 1));
      }
      painter.Lines(title, kHead, WordsOf(c), at);
    };
  }
  rows_.push_back(std::move(row));
}

bool GroupList::TapRow(const std::u16string& words) {
  for (const auto& [title, tap] : named_) {
    if (title == words && tap) {
      Action action = tap;  // (which may fill the list anew)
      action();
      return true;
    }
  }
  return false;
}

void GroupList::Add(const Item& item) {
  named_.emplace_back(item.title, item.tap);
  group_.push_back(item);
}

void GroupList::EndGroup() {
  for (size_t i = 0; i < group_.size(); ++i) {
    const Item item = group_[i];
    const bool first = i == 0, last = i + 1 == group_.size();
    const int inside = width() - P(2 * (kSide + kInside));
    int right = 0;  // what is at the right side
    if (item.kind == Item::kSwitch) {
      right = SwitchSize().width() + P(8);
    } else if (item.kind == Item::kOpens) {
      right = P(20);
    } else if (item.kind == Item::kCheck) {
      right = P(22);
    }
    const int title_wide = TextWidth(item.title, kWords);
    int detail = item.detail.empty() ? 0 : std::min(TextWidth(item.detail, kWords) + 2, inside - right - P(60));
    int title_room = inside - right - (detail ? detail + P(8) : 0) - (item.link ? P(28) : 0);
    if (detail && title_wide > title_room) {
      // (The title first: the detail gives way, but not all of it.)
      detail = std::max(std::min(detail, inside * 2 / 5), inside - right - title_wide - P(8));
      title_room = inside - right - detail - P(8);
    }
    const int lines = item.kind == Item::kButton ? P(20) : TextHeight(item.title, kWords, std::max(P(40), title_room));
    const int below = item.below.empty() ? 0 : TextHeight(item.below, kSmall, inside - right);
    Row row;
    row.height = item.height ? P(item.height) : std::max(P(kItem), lines + below + P(16));
    row.draw = [=](Painter& painter, const gfx::Rect& box, bool pressed) {
      const Palette& c = Colors();
      gfx::Rect group = box;
      group.Inset(gfx::Insets::VH(0, P(kSide)));
      DrawGroup(painter, group, first, last, pressed && item.kind != Item::kSwitch);
      gfx::Rect in = group;
      in.Inset(gfx::Insets::VH(0, P(kInside)));
      const SkColor color = item.dim ? c.disabled_icon : item.link ? c.accent : c.text;
      if (item.kind == Item::kButton) {
        painter.Text(item.title, kWords, item.dim ? c.disabled_icon : item.link ? c.accent : Rgb(0xd93026), in, Align::kCenter);
        return;
      }
      int x = in.x();
      if (item.link) {
        DrawIcon(painter, Icon::kGlobe, 20, c.accent, gfx::Rect(x, in.y(), P(20), in.height()));
        x += P(28);
      }
      const int top = in.y() + (in.height() - lines - below) / 2;
      painter.Lines(item.title, kWords, color, gfx::Rect(x, top, title_room, lines));
      if (below) {
        painter.Lines(item.below, kSmall, c.secondary_text, gfx::Rect(x, top + lines, inside - right, below));
      }
      const gfx::Rect end(in.right() - right, in.y(), right, in.height());
      if (detail) {
        painter.Text(item.detail, kWords, c.secondary_text, gfx::Rect(end.x() - detail, in.y(), detail, in.height()), Align::kRight);
      }
      switch (item.kind) {
        case Item::kOpens:
          DrawChevron(painter, end, Rgb(c.dark ? 0x8a8a8a : 0x7f7f7f));
          break;
        case Item::kCheck:
          if (item.on) {
            DrawIcon(painter, Icon::kCheck, 16, c.accent, end);
          }
          break;
        case Item::kSwitch: {
          const gfx::Size size = SwitchSize();
          DrawSwitch(painter,
                     gfx::Rect(in.right() - size.width() + P(3), in.y() + (in.height() - size.height()) / 2, size.width(), size.height()),
                     item.on);
          break;
        }
        default:
          break;
      }
    };
    if (!item.dim) {
      row.tap = item.tap;
    }
    row.erase = item.erase;
    item_rows_.push_back(static_cast<int>(rows_.size()));
    rows_.push_back(std::move(row));
  }
  group_.clear();
}

void GroupList::Footer(const std::u16string& text) {
  EndGroup();
  if (text.empty()) {
    return;
  }
  const int wide = width() - P(2 * (kSide + 9)), lines = TextHeight(text, kFoot, wide);
  Row row;
  row.height = P(8) + lines + P(6);
  row.draw = [text, wide, lines](Painter& painter, const gfx::Rect& box, bool) {
    const Palette& c = Colors();
    const gfx::Rect at(box.x() + P(kSide + 9), box.y() + P(8), wide, lines);
    if (!c.dark) {
      painter.Lines(text, kFoot, SK_ColorWHITE, at + gfx::Vector2d(0, 1), Align::kCenter);
    }
    painter.Lines(text, kFoot, WordsOf(c), at, Align::kCenter);
  };
  rows_.push_back(std::move(row));
}

gfx::Rect GroupList::FrameOf(int index) const {
  return index < 0 || index >= static_cast<int>(item_rows_.size()) ? gfx::Rect() : RowFrame(item_rows_[index]);
}

}  // namespace venetium
