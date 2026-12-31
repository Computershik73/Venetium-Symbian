// Copyright 2026 The Venetium-symbian Authors. GPL-3.0 (see LICENSE).
//
// The menu, a page's own menu and questions (the iOS port's vi_browser_menu.mm):
// cards with a shadow, the menu's with an arrow to its button.

#include <algorithm>
#include <cmath>
#include <optional>
#include <utility>

#include "base/compiler_specific.h"
#include "third_party/skia/include/core/SkPathBuilder.h"
#include "venetium_symbian/shell/vs_browser.h"
#include "venetium_symbian/shell/vs_downloads.h"
#include "venetium_symbian/shell/vs_look.h"
#include "venetium_symbian/shell/vs_store.h"
#include "venetium_symbian/shell/vs_strings.h"
#include "venetium_symbian/shell/vs_update.h"

namespace venetium {

namespace {

constexpr float kLeastWidth = 210, kMostWidth = 290, kIconRowHeight = 48, kRowHeight = 44, kSide = 14, kCheck = 18,
                kRadius = 5, kArrow = 10, kMargin = 6, kShadow = 8;
constexpr Font kRowFont = {17};

int WidthFor(const std::vector<std::u16string>& titles, int besides) {
  int width = P(kLeastWidth);
  for (const std::u16string& title : titles) {
    width = std::max(width, TextWidth(title, kRowFont) + besides);
  }
  return std::min(width, P(kMostWidth));
}

// A command's row, with a line over it unless it is the first.
class MenuRow : public Button {
 public:
  MenuRow(const std::u16string& title, bool first, int check) : title_(title), first_(first), check_(check) {}
  void Draw(Painter& painter) override {
    const Palette& c = Colors();
    if (pressed()) {
      painter.Fill(bounds(), c.highlight);
    }
    if (!first_) {
      painter.Fill(gfx::Rect(width(), 1), c.menu_edge);
    }
    const int side = P(kSide), mark = check_ >= 0 ? P(kCheck + 8) : 0;
    // (One size for every command, but for a very long one.)
    const gfx::Rect box(side, 0, width() - 2 * side - mark, height());
    painter.Text(title_, Fitting(title_, kRowFont, box.width(), 13), enabled() ? c.text : c.disabled_icon, box);
    if (check_ == 1) {
      DrawIcon(painter, Icon::kCheck, kCheck, enabled() ? c.accent : c.disabled_icon,
               gfx::Rect(width() - side - P(kCheck), 0, P(kCheck), height()));
    }
  }

 private:
  const std::u16string title_;
  const bool first_;
  const int check_;  // -1: none
};

class MenuIcon : public Button {
 public:
  explicit MenuIcon(Icon icon) : icon_(icon) {}
  void Draw(Painter& painter) override {
    const Palette& c = Colors();
    if (pressed()) {
      painter.Fill(bounds(), c.highlight);
    }
    DrawIcon(painter, icon_, 24,
             !enabled()                      ? c.disabled_icon
             : icon_ == Icon::kStarFilled ? c.accent
                                             : c.icon,
             bounds(), enabled() ? c.icon_light : 0);
  }

 private:
  const Icon icon_;
};

class Line : public View {
 public:
  void Draw(Painter& painter) override { painter.Fill(bounds(), Colors().menu_edge); }
};

// A box with a shadow, and an arrow out of its top (or its bottom) to what it
// belongs to, if it has one. What is in it is put into inside().
class Card : public View {
 public:
  Card() { inside_ = Make<Inside>(); }
  View* inside() { return inside_; }

  void Place(const gfx::Rect& box, std::optional<gfx::Point> arrow = std::nullopt) {
    const int around = P(kShadow) + P(kArrow);
    gfx::Rect frame = box;
    frame.Outset(around);
    SetFrame(frame);
    inside_->SetFrame(gfx::Rect(around, around, box.width(), box.height()));
    box_ = gfx::RectF(inside_->frame());
    arrow_ = 0;
    if (arrow) {
      over_ = arrow->y() < box.CenterPoint().y();
      arrow_ = std::clamp<float>(arrow->x() - frame.x(), box_.x() + P(kRadius + kArrow), box_.right() - P(kRadius + kArrow));
    }
  }
  gfx::Rect box() const {
    return inside_->frame() + frame().OffsetFromOrigin();
  }

  void Draw(Painter& painter) override {
    const Palette& c = Colors();
    const float r = kRadius * PointScale();
    // (The shadow: a few outlines, each paler and larger. A real blur of so large a
    // card takes this processor 40 ms.)
    const int steps = P(kShadow) / 2;
    for (int i = steps; i > 0; --i) {
      gfx::RectF ring = box_;
      ring.Outset(i * 2.f);
      ring.Offset(0, P(2));
      painter.Round(ring, r + i * 2, SkColorSetA(SK_ColorBLACK, (c.dark ? 34 : 22) - i));
    }
    gfx::RectF edge = box_;
    edge.Outset(1);
    if (arrow_ > 0) {
      const float a = kArrow * PointScale(), y = over_ ? box_.y() : box_.bottom(), tip = over_ ? y - a : y + a;
      auto arrow = [&](float more) {
        SkPathBuilder path;
        path.moveTo(arrow_ - a - more, y).lineTo(arrow_, over_ ? tip - more : tip + more).lineTo(arrow_ + a + more, y);
        path.close();
        return path.detach();
      };
      painter.Path(arrow(1.2f), c.menu_edge);
      painter.Round(edge, r + 1, c.menu_edge);
      painter.Round(box_, r, c.menu);
      painter.Path(arrow(0), c.menu);
      painter.Fill(gfx::Rect(static_cast<int>(arrow_ - a) + 1, static_cast<int>(y) - 1, static_cast<int>(2 * a) - 2, 2), c.menu);
      return;
    }
    painter.Round(edge, r + 1, c.menu_edge);
    painter.Round(box_, r, c.menu);
  }

 private:
  // (Round corners: a lit row at an end keeps to them.)
  class Inside : public View {};
  raw_ptr<View> inside_;
  gfx::RectF box_;
  float arrow_ = 0;
  bool over_ = true;
};

// All of the screen, with a card on it: a tap beside the card closes it.
class CardOverlay : public View, public Overlay {
 public:
  CardOverlay() { size_ = Root::Get().size(); }

  void Close() { Discard(); }
  void GoBack() override { Close(); }
  Overlay* AsOverlay() override { return this; }
  bool TouchDown(const gfx::Point& at) override { return true; }
  void TouchUp(const gfx::Point& at) override {
    if (!card_->box().Contains(at)) {
      Close();
    }
  }
  // (The phone was turned: the card is where it no longer belongs.)
  void Layout() override {
    if (Root::Get().size() != size_) {
      Close();
    }
  }

 protected:
  raw_ptr<Card> card_ = nullptr;

 private:
  gfx::Size size_;
};

class Menu : public CardOverlay {
 public:
  explicit Menu(const gfx::Rect& anchor) {
    SetFrame(gfx::Rect(Root::Get().size()));
    Browser& browser = Browser::Get();
    const Tab* tab = browser.selected();
    const bool page = tab && !tab->ntp && tab->shell;

    struct Item {
      const char* title;
      void (Browser::*what)();
      bool enabled;
      int check = -1;
    };
    // (A newer version is the first thing in it, until one has it.)
    const std::u16string update = Updater::Get().Line();
    std::vector<Item> items = {
        {"New tab", &Browser::NewTab, true},
        {"Bookmarks", &Browser::ShowBookmarks, true},
        {"Recent tabs", &Browser::ShowRecentTabs, true},
        {"History", &Browser::ShowHistory, true},
        {"Downloads", &Browser::ShowDownloads, true},
        {"Find in page", &Browser::ShowFindBar, page},
        {"Desktop site", &Browser::ToggleDesktopSite, page, browser.IsDesktopSite() ? 1 : 0},
        {"Block ads", &Browser::ToggleAdBlockForSite, page, browser.IsAdBlockOn() ? 1 : 0},
        {"Clear browsing data", &Browser::ShowClearData, true},
        {"Settings", &Browser::ShowSettings, true},
        {"About Venetium", &Browser::ShowAbout, true},
        // (An iPhone has a button for it.)
        {"Exit", &Browser::ExitIfDone, true},
    };
    if (!update.empty()) {
      items.insert(items.begin(), {nullptr, &Browser::ShowUpdate, true});
    }
    std::vector<std::u16string> titles;
    for (const Item& item : items) {
      titles.push_back(!item.title                              ? update
                       : item.what == &Browser::ShowDownloads ? Downloads::Get().Line()
                                                              : L(item.title));
    }
    const int width = std::min(WidthFor(titles, P(2 * kSide + kCheck + 8)), Root::Get().size().width() - 2 * P(kMargin));

    card_ = Make<Card>();
    // What a narrow toolbar has no room for, as icons in the first row.
    const struct {
      Icon icon;
      void (Browser::*what)();
      bool enabled;
    } icons[] = {
        {Icon::kForward, &Browser::GoForward, browser.CanGoForward()},
        {browser.IsBookmarked() ? Icon::kStarFilled : Icon::kStar, &Browser::ToggleBookmark, page},
        {Icon::kHome, &Browser::GoHome, tab && !tab->ntp},
        {Icon::kShare, &Browser::Share, page},
        {page && tab->loading ? Icon::kClose : Icon::kReload, &Browser::ReloadOrStop, page},
    };
    const int above = P(kIconRowHeight), count = static_cast<int>(std::size(icons)), column = width / count;
    int i = 0;
    for (const auto& icon : icons) {
      MenuIcon* button = card_->inside()->Make<MenuIcon>(icon.icon);
      button->SetFrame(gfx::Rect(i * column, 0, i == count - 1 ? width - i * column : column, above - 1));
      button->SetEnabled(icon.enabled);
      button->on_tap = Then(icon.what);
      ++i;
    }
    card_->inside()->Make<Line>()->SetFrame(gfx::Rect(0, above - 1, width, 1));

    Scroller* list = card_->inside()->Make<Scroller>();
    const int row = P(kRowHeight);
    int y = 0;
    for (size_t n = 0; n < items.size(); ++n) {
      const Item& item = items[n];
      MenuRow* button = list->content()->Make<MenuRow>(titles[n], n == 0, item.check);
      button->SetFrame(gfx::Rect(0, y, width, row));
      button->SetEnabled(item.enabled);
      button->on_tap = Then(item.what);
      y += row;
    }

    // Down from the menu's button, or up from it where the toolbar is at the bottom;
    // as tall as the screen lets it be.
    const gfx::Size size = Root::Get().size();
    const bool up = anchor.CenterPoint().y() > size.height() / 2;
    const int point = up ? anchor.y() + P(6) : anchor.bottom() - P(6), arrow = P(kArrow), margin = P(kMargin);
    const int room = up ? point - arrow - margin : size.height() - margin - point - arrow;
    int height = std::min(y, room - above);
    if (height < y) {
      // (Half a row at its end says that there are more.)
      height = static_cast<int>((std::floor(static_cast<float>(height) / row - 0.5f) + 0.5f) * row);
    }
    height = std::max(row, height);
    list->SetFrame(gfx::Rect(0, above, width, height));
    list->SetContentHeight(y);
    list->set_foot(P(kRadius) + 1);
    const int all = above + height, right = std::min(anchor.right(), size.width()) - margin;
    card_->Place(gfx::Rect(std::max(margin, right - width), up ? point - arrow - all : point + arrow, width, all),
                 gfx::Point(anchor.CenterPoint().x(), point));
    list->FlashBar();
  }

 private:
  Action Then(void (Browser::*what)()) {
    return [this, what] {
      Close();
      (Browser::Get().*what)();
    };
  }
};

int g_last_number = 0;

class ContextMenu : public CardOverlay {
 public:
  ContextMenu(const gfx::Point& at, const std::u16string& title, std::vector<std::pair<std::u16string, Action>> commands)
      : title_(title) {
    const gfx::Size size = Root::Get().size();
    SetFrame(gfx::Rect(size));
    std::vector<std::u16string> words;
    for (const auto& [word, action] : commands) {
      words.push_back(word);
    }
    const int width = std::min(WidthFor(words, P(2 * kSide)), size.width() - 2 * P(kMargin)), row = P(kRowHeight);
    card_ = Make<Card>();
    int y = 0;
    if (!title.empty()) {
      Label* label = card_->inside()->Make<Label>(Font{13}, Colors().secondary_text);
      label->set_lines(true);
      label->SetText(title);
      const int lines = std::min(P(36), TextHeight(title, {13}, width - 2 * P(kSide)));
      label->SetFrame(gfx::Rect(P(kSide), P(8), width - 2 * P(kSide), lines));
      y = lines + P(16);
    }
    for (auto& [word, action] : commands) {
      MenuRow* button = card_->inside()->Make<MenuRow>(word, y == 0, -1);
      button->SetFrame(gfx::Rect(0, y, width, row));
      button->on_tap = [this, action] {
        Close();
        action();
      };
      buttons_.emplace_back(word, button);
      y += row;
    }
    // Under the finger, or over it where there is no room under it: what was
    // pressed stays in sight.
    const int margin = P(kMargin), bottom = size.height() - Root::Get().keyboard() - margin - y;
    int top = at.y() + P(24);
    if (top > bottom) {
      top = at.y() - P(24) - y;
    }
    top = std::max(margin, std::min(top, bottom));
    const int left = std::clamp(at.x() - width / 2, margin, std::max(margin, size.width() - margin - width));
    card_->Place(gfx::Rect(left, top, width, y));
  }
  bool Press(const std::u16string& words) override {
    for (const auto& [word, button] : buttons_) {
      if (word == words) {
        Action action = button->on_tap;
        action();
        return true;
      }
    }
    return false;
  }

 private:
  std::vector<std::pair<std::u16string, raw_ptr<Button>>> buttons_;
  int ContextMenuNumber() const override { return number_; }
  const int number_ = ++g_last_number;
  const std::u16string title_;
};

// ---- a page's list ------------------------------------------------------------------------------------------------

// Its rows are as high as a finger is wide, and are scrolled where there are many.
class ChoiceList : public CardOverlay {
 public:
  using Chosen = std::function<void(std::optional<std::vector<int>>)>;
  ChoiceList(const gfx::Rect& at, std::vector<Browser::Choice> choices, bool several, Chosen chosen)
      : choices_(std::move(choices)), several_(several), chosen_(std::move(chosen)) {
    const gfx::Size size = Root::Get().size();
    SetFrame(gfx::Rect(size));
    const int margin = P(kMargin + kShadow), side = P(kSide), mark = P(kCheck + 8);
    int width = std::max(P(kLeastWidth), std::min(at.width(), P(kMostWidth)));
    for (const Browser::Choice& choice : choices_) {
      width = std::max(width, TextWidth(choice.title, kRowFont) + 2 * side + mark + Inset(choice));
    }
    width = std::min({width, P(kMostWidth), size.width() - 2 * margin});
    card_ = Make<Card>();
    table_ = card_->inside()->Make<Table>();
    std::vector<Row> rows;
    int all = 0, first = -1;
    for (size_t i = 0; i < choices_.size(); ++i) {
      const Browser::Choice& choice = choices_[i];
      const int room = width - 2 * side - mark;
      Row row;
      row.height = choice.line ? P(9) : choice.heading ? P(30) : TextWidth(choice.title, kRowFont) > room - Inset(choice)
                       ? std::max(P(kRowHeight) + 1, TextHeight(choice.title, {15}, room - Inset(choice)) + P(18))
                       : P(kRowHeight);
      row.draw = [this, i](Painter& painter, const gfx::Rect& box, bool pressed) { DrawRow(painter, box, i, pressed); };
      if (!choice.heading && !choice.line && choice.enabled) {
        row.tap = [this, i] { Tap(i); };
      }
      if (choice.chosen && first < 0) {
        first = all;
      }
      all += row.height;
      rows.push_back(std::move(row));
    }
    const int foot = several_ ? P(kRowHeight) : 0;
    const int room = size.height() - Root::Get().keyboard() - 2 * margin;
    // (The rows keep off the round corners: scrolled, they would take those along.)
    const int edge = P(kRadius);
    const int height = std::min(all, room - foot - 2 * edge);
    // Below what it belongs to, or as near to that as there is room.
    const int left = std::clamp(at.x(), margin, std::max(margin, size.width() - margin - width));
    const int top = std::clamp(at.bottom() + P(2), margin, std::max(margin, margin + room - height - foot - 2 * edge));
    card_->Place(gfx::Rect(left, top, width, height + foot + 2 * edge));
    table_->SetFrame(gfx::Rect(0, edge, width, height));
    table_->SetRows(std::move(rows));
    table_->LayoutNow();
    if (first > 0) {
      table_->ScrollTo(std::clamp(first - (height - P(kRowHeight)) / 2, 0, std::max(0, all - height)));
    }
    if (several_) {
      MenuRow* done = card_->inside()->Make<MenuRow>(L("Done"), false, -1);
      done->SetFrame(gfx::Rect(0, edge + height, width, foot));
      done->on_tap = [this] { Finish(); };
    }
  }
  ~ChoiceList() override {
    if (chosen_) {
      std::exchange(chosen_, {})(std::nullopt);
    }
  }
  bool Press(const std::u16string& words) override {
    for (size_t i = 0; i < choices_.size(); ++i) {
      if (choices_[i].title == words && !choices_[i].heading && choices_[i].enabled) {
        Tap(i);
        return true;
      }
    }
    if (several_ && words == L("Done")) {
      Finish();
      return true;
    }
    return false;
  }
  int ContextMenuNumber() const override { return number_; }

 private:
  // (What is under a heading.)
  static int Inset(const Browser::Choice& choice) { return choice.within ? P(12) : 0; }
  void DrawRow(Painter& painter, const gfx::Rect& box, size_t i, bool pressed) {
    const Palette& c = Colors();
    const Browser::Choice& choice = choices_[i];
    const int side = P(kSide);
    if (choice.line) {
      painter.Fill(gfx::Rect(box.x(), box.CenterPoint().y(), box.width(), 1), c.menu_edge);
      return;
    }
    if (pressed) {
      painter.Fill(box, c.highlight);
    }
    if (i) {
      painter.Fill(gfx::Rect(box.x(), box.y(), box.width(), 1), c.menu_edge);
    }
    if (choice.heading) {
      painter.Text(choice.title, {13, true}, c.secondary_text, gfx::Rect(box.x() + side, box.y(), box.width() - 2 * side, box.height()));
      return;
    }
    const SkColor color = choice.enabled ? c.text : c.disabled_icon;
    const int from = side + Inset(choice);
    gfx::Rect words(box.x() + from, box.y(), box.width() - from - side - P(kCheck + 8), box.height());
    if (box.height() > P(kRowHeight)) {
      const int high = std::min(TextHeight(choice.title, {15}, words.width()), box.height());
      words.Inset(gfx::Insets::VH((box.height() - high) / 2, 0));
      painter.Lines(choice.title, {15}, color, words);
    } else {
      painter.Text(choice.title, kRowFont, color, words);
    }
    if (choice.chosen) {
      DrawIcon(painter, Icon::kCheck, kCheck, choice.enabled ? c.accent : c.disabled_icon,
               gfx::Rect(box.right() - side - P(kCheck), box.y(), P(kCheck), box.height()));
    }
  }
  void Tap(size_t i) {
    if (several_) {
      choices_[i].chosen = !choices_[i].chosen;
      table_->Reload();
      return;
    }
    for (Browser::Choice& choice : choices_) {
      choice.chosen = false;
    }
    choices_[i].chosen = true;
    Finish();
  }
  void Finish() {
    std::vector<int> which;
    for (size_t i = 0; i < choices_.size(); ++i) {
      if (choices_[i].chosen) {
        which.push_back(static_cast<int>(i));
      }
    }
    Chosen chosen = std::exchange(chosen_, {});
    Close();
    chosen(std::move(which));
  }

  std::vector<Browser::Choice> choices_;
  const bool several_;
  Chosen chosen_;
  raw_ptr<Table> table_ = nullptr;
  const int number_ = ++g_last_number;
};

// ---- a question --------------------------------------------------------------------------------------------------

// As UIAlertView: a title, words, a line to type into if there is one, and the
// answers side by side, or one below the other where they have no room.
class Question : public View, public Overlay {
 public:
  Question(const std::u16string& title, const std::u16string& text, std::vector<Answer> answers,
           std::shared_ptr<std::u16string> value, bool in_colors)
      : in_colors_(in_colors), title_(title), text_(text.substr(0, 1500)), answers_(std::move(answers)), value_(std::move(value)) {
    for (size_t i = 0; i < answers_.size(); ++i) {
      buttons_.push_back(Make<AnswerButton>(this, i));
    }
    if (value_) {
      field_ = Make<Field>(Font{16}, Rgb(0x222222), SK_ColorWHITE);
      field_->text = *value_;
      field_->on_change = [this] { *value_ = field_->text; };
      field_->on_enter = [this] { Choose(answers_.size() - 1); };
    }
    SetFrame(gfx::Rect(Root::Get().size()));
  }
  void Ready() {
    if (field_) {
      field_->Begin(true);
    }
  }

  Overlay* AsOverlay() override { return this; }
  // (Back is the answer that does nothing: the first.)
  void GoBack() override { Choose(0); }
  bool TouchDown(const gfx::Point& at) override { return true; }

  void Layout() override {
    const int width = std::min(P(284), this->width() - 2 * P(8)), inside = width - 2 * P(16);
    const int title = title_.empty() ? 0 : TextHeight(title_, {17, true}, inside);
    const int most = height() - Root::Get().keyboard() - P(160);
    const int text = text_.empty() ? 0 : std::min(std::max(P(20), most), TextHeight(text_, {15}, inside));
    int y = in_colors_ ? P(11) : P(16);
    title_box_ = gfx::Rect(P(16), y, inside, title);
    if (in_colors_) {
      // (Its title is on a bar of its own.)
      head_ = y + title + P(11);
      y = head_ + P(12);
    } else {
      y += title ? title + P(8) : 0;
    }
    text_box_ = gfx::Rect(P(16), y, inside, text);
    y += text ? text + P(12) : 0;
    if (field_) {
      field_box_ = gfx::Rect(P(16), y, inside, P(32));
      y += P(32) + P(12);
    }
    const int button = P(42), gap = P(8);
    const bool beside = buttons_.size() == 2 && std::ranges::all_of(answers_, [&](const Answer& answer) {
      return TextWidth(answer.word, {16, true}) < (inside - gap) / 2 - P(8);
    });
    const int buttons = beside ? button : static_cast<int>(buttons_.size()) * (button + gap) - gap;
    const int all = y + buttons + P(12);
    box_ = gfx::Rect((this->width() - width) / 2, std::max(P(4), (height() - Root::Get().keyboard() - all) / 2), width, all);
    for (size_t i = 0; i < buttons_.size(); ++i) {
      const int half = (inside - gap) / 2;
      const int n = static_cast<int>(i);
      buttons_[i]->SetFrame(beside ? gfx::Rect(box_.x() + P(16) + n * (half + gap), box_.y() + y, half, button)
                                   : gfx::Rect(box_.x() + P(16), box_.y() + y + n * (button + gap), inside, button));
    }
    if (field_) {
      field_->SetFrame(gfx::Rect(box_.x() + field_box_.x() + P(8), box_.y() + field_box_.y() + 4,
                                 field_box_.width() - P(16), field_box_.height() - 8));
    }
  }

  void Draw(Painter& painter) override {
    painter.Fill(bounds(), 0x66000000);
    if (in_colors_) {
      DrawInColors(painter);
      return;
    }
    // (Dark blue glass with a white edge, as iOS 6 had it.)
    const float r = 10 * PointScale();
    gfx::RectF edge(box_);
    edge.Outset(2);
    painter.Round(edge, r + 2, 0xffe0e4ec);
    {
      Painter::Clip clip(painter, gfx::RectF(box_), r);
      painter.Gradient(box_, Rgb(0x4a5a7c), Rgb(0x16264a));
    }
    const gfx::Vector2d at = box_.OffsetFromOrigin();
    painter.Lines(title_, {17, true}, SK_ColorWHITE, title_box_ + at, Align::kCenter);
    {
      Painter::Clip clip(painter, gfx::RectF(text_box_ + at));
      painter.Lines(text_, {15}, SK_ColorWHITE, text_box_ + at, Align::kCenter);
    }
    if (field_) {
      painter.Fill(field_box_ + at, SK_ColorWHITE);
    }
  }

  void DrawInColors(Painter& painter) {
    const Palette& c = Colors();
    const float r = 6 * PointScale();
    gfx::RectF edge(box_);
    edge.Outset(1);
    painter.Round(edge, r + 1, c.dark ? c.menu_edge : c.bar_edge);
    {
      Painter::Clip clip(painter, gfx::RectF(box_), r);
      painter.Fill(box_, c.menu);
      const gfx::Rect head(box_.x(), box_.y(), box_.width(), head_);
      painter.Gradient(head, c.bar_top, c.bar_bottom);
      painter.Fill(gfx::Rect(head.x(), head.y(), head.width(), 1), c.bar_line);
      painter.Fill(gfx::Rect(head.x(), head.bottom() - 1, head.width(), 1), c.bar_edge);
    }
    const gfx::Vector2d at = box_.OffsetFromOrigin();
    painter.Lines(title_, {17, true}, c.text, title_box_ + at, Align::kCenter);
    Painter::Clip clip(painter, gfx::RectF(text_box_ + at));
    painter.Lines(text_, {15}, c.text, text_box_ + at, Align::kCenter);
  }

  void Choose(size_t index) override {
    if (index >= answers_.size() || done_) {
      return;
    }
    done_ = true;
    if (field_) {
      *value_ = field_->text;
      field_->End();
    }
    Action action = answers_[index].action;
    Discard();
    if (action) {
      action();
    }
  }

 private:
  class AnswerButton : public Button {
   public:
    AnswerButton(Question* question, size_t index) : question_(question), index_(index) {
      on_tap = [this] { question_->Choose(index_); };
    }
    void Draw(Painter& painter) override {
      const Answer& answer = question_->answers_[index_];
      const float r = 5 * PointScale();
      const Font font = Fitting(answer.word, {16, true}, width() - P(8), 11);
      if (question_->in_colors_) {
        const Palette& c = Colors();
        if (answer.strong) {
          DrawBox(painter, bounds(), 4, Rgb(0x2c64ab), Rgb(0x234f88), pressed() ? Rgb(0x2f6fc0) : Rgb(0x4a8ddc),
                  pressed() ? Rgb(0x285fa6) : Rgb(0x2f6fc0));
        } else {
          DrawBox(painter, bounds(), 4, c.field_edge_top, c.field_edge, pressed() ? c.highlight : c.dark ? c.bar_top : c.field,
                  pressed() ? c.highlight : c.dark ? c.bar_bottom : c.bar_top);
        }
        painter.Text(answer.word, font, answer.strong ? SK_ColorWHITE : c.text, bounds(), Align::kCenter);
        return;
      }
      painter.Round(gfx::RectF(bounds()), r, Rgb(0x0b1730));
      gfx::Rect inside = bounds();
      inside.Inset(1);
      Painter::Clip clip(painter, gfx::RectF(inside), r - 1);
      const bool strong = answer.strong;
      painter.Gradient(inside, pressed() ? Rgb(0x8ea4c8) : strong ? Rgb(0x8393b2) : Rgb(0x55668a),
                       pressed() ? Rgb(0x3f5a8c) : strong ? Rgb(0x47597f) : Rgb(0x2b3c63));
      painter.Text(answer.word, font, SK_ColorWHITE, bounds(), Align::kCenter);
    }

   private:
    raw_ptr<Question> question_;
    const size_t index_;
  };

  const bool in_colors_;
  int head_ = 0;  // how high its title's bar is
  const std::u16string title_, text_;
  std::vector<Answer> answers_;
  std::shared_ptr<std::u16string> value_;
  std::vector<raw_ptr<AnswerButton>> buttons_;
  raw_ptr<Field> field_ = nullptr;
  gfx::Rect box_, title_box_, text_box_, field_box_;
  bool done_ = false;
};

}  // namespace

void OpenMenu(const gfx::Rect& anchor) {
  Browser::Get().AddOverlay(std::make_unique<Menu>(anchor));
}

int Browser::ShowContextMenu(const gfx::Point& at, const std::u16string& title,
                              std::vector<std::pair<std::u16string, Action>> commands) {
  if (commands.empty()) {
    return 0;
  }
  HideContextMenu();  // (One at a time.)
  AddOverlay(std::make_unique<ContextMenu>(at, title, std::move(commands)));
  return g_last_number;
}

int Browser::ShowChoices(const gfx::Rect& at, std::vector<Choice> choices, bool several,
                         std::function<void(std::optional<std::vector<int>>)> chosen) {
  HideContextMenu();
  AddOverlay(std::make_unique<ChoiceList>(at, std::move(choices), several, std::move(chosen)));
  return g_last_number;
}

void Browser::HideContextMenu(int number) {
  for (const auto& view : Root::Get().window()->children()) {
    const int its = view->AsOverlay() ? view->AsOverlay()->ContextMenuNumber() : 0;
    if (its && (!number || its == number)) {
      view->Discard();
      return;
    }
  }
}

bool Browser::HasContextMenu(int number) const {
  return std::ranges::any_of(Root::Get().window()->children(), [number](const auto& view) {
    const int its = view->AsOverlay() ? view->AsOverlay()->ContextMenuNumber() : 0;
    return its && (!number || its == number);
  });
}

void Ask(const std::u16string& title, const std::u16string& text, std::vector<Answer> answers,
         std::shared_ptr<std::u16string> field, bool in_colors) {
  auto question = std::make_unique<Question>(title, text, std::move(answers), std::move(field), in_colors);
  Question* raw = question.get();
  Browser::Get().AddOverlay(std::move(question));
  raw->Ready();
}

}  // namespace venetium
