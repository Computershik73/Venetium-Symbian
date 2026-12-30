// Copyright 2026 The Venetium-symbian Authors. GPL-3.0 (see LICENSE).
//
// The tabs as cards over each other (the iOS port's vi_tab_stack.mm): the page's
// picture on each, a piece of its frame with its title and a cross; a tap opens
// one, a throw to the side closes it.

#include <algorithm>
#include <utility>

#include "venetium_symbian/shell/vs_browser.h"
#include "venetium_symbian/shell/vs_look.h"
#include "venetium_symbian/shell/vs_site_icons.h"
#include "venetium_symbian/shell/vs_strings.h"

namespace venetium {

namespace {

constexpr float kBar = 44, kEdge = 5, kShadow = 10, kLeastDown = 92, kMostDown = 168;

// (Drawn as one view, card by card: so a card that is thrown moves over the
// others.)
class Cards : public View {
 public:
  explicit Cards(std::function<void()> changed) : changed_(std::move(changed)) {}

  void Place(int width, int height, int down) {
    card_ = gfx::Size(width, height);
    down_ = down;
    left_ = (this->width() - width) / 2;
  }
  void Reset() {
    moving_ = -1;
    pressed_ = down_at_cross_ = false;
    animation_.Stop();
  }
  int TopOf(int index) const { return P(kShadow) + index * down_; }

  void Draw(Painter& painter) override {
    const auto& tabs = Browser::Get().tabs();
    const SkRect seen = painter.canvas()->getLocalClipBounds();
    for (int i = 0; i < static_cast<int>(tabs.size()); ++i) {
      const bool last = i + 1 == static_cast<int>(tabs.size());
      gfx::Rect box(left_, TopOf(i), card_.width(), card_.height());
      const int shown = last || i == moving_ || i + 1 == moving_ ? box.height() : std::min(box.height(), down_ + P(8));
      if (box.y() - P(kShadow) > seen.bottom() || box.y() + shown < seen.top()) {
        continue;
      }
      // (What the next card covers of it is not drawn.)
      Painter::Clip clip(painter, gfx::RectF(0, box.y() - P(kShadow), width(), shown + P(kShadow)));
      if (i == moving_ && moved_) {
        box.Offset(moved_, 0);
        const float gone = std::min(1.f, std::abs(static_cast<float>(moved_)) / card_.width());
        const SkRect all = SkRect::MakeXYWH(box.x() - 1, box.y() - P(kShadow), box.width() + 2, box.height() + P(kShadow));
        painter.canvas()->saveLayerAlphaf(&all, 1 - 0.7f * gone);
        DrawOne(painter, *tabs[i], box);
        painter.canvas()->restore();
      } else {
        DrawOne(painter, *tabs[i], box);
      }
    }
  }

  bool TouchDown(const gfx::Point& at) override {
    if (animation_.running()) {
      return true;
    }
    from_ = last_ = at;
    last_time_ = base::TimeTicks::Now();
    speed_ = 0;
    moving_ = IndexAt(at);
    moved_ = 0;
    sideways_ = false;
    down_at_cross_ = moving_ >= 0 && CrossOf(moving_).Contains(at);
    pressed_ = moving_ >= 0;
    return true;
  }
  void TouchMoved(const gfx::Point& at) override {
    if (!pressed_) {
      return;
    }
    const base::TimeTicks now = base::TimeTicks::Now();
    const float ms = std::max(1.0, (now - last_time_).InMillisecondsF());
    speed_ = speed_ * 0.4f + 0.6f * (at.x() - last_.x()) / ms * 1000;
    last_ = at;
    last_time_ = now;
    const int dx = at.x() - from_.x();
    if (!sideways_ && std::abs(dx) > P(8)) {
      sideways_ = true;
    }
    if (sideways_) {
      Move(dx);
    }
  }
  void TouchUp(const gfx::Point& at) override {
    if (!pressed_) {
      return;
    }
    pressed_ = false;
    const int index = moving_;
    const auto& tabs = Browser::Get().tabs();
    if (index < 0 || index >= static_cast<int>(tabs.size())) {
      return;
    }
    Tab* tab = tabs[index].get();
    if (sideways_) {
      const bool out = std::abs(moved_) > card_.width() * 2 / 5 || (std::abs(speed_) > P(600) && speed_ * moved_ > 0);
      out ? ThrowOut(tab, moved_ > 0) : Return();
      return;
    }
    if (down_at_cross_) {
      if (CrossOf(index).Contains(at)) {
        ThrowOut(tab, true);
      }
      return;
    }
    Browser::Get().SelectTab(tab);
  }
  void TouchCancelled() override {
    if (pressed_ && sideways_) {
      Return();
    }
    pressed_ = false;
  }

 private:
  void DrawOne(Painter& painter, const Tab& tab, const gfx::Rect& box) {
    const Palette& c = Colors();
    const bool front = &tab == Browser::Get().selected();
    DrawCardShadow(painter, gfx::Rect(box.x() + P(3), box.y() - P(kShadow), box.width() - P(6), P(kShadow + 3)));
    DrawCard(painter, box);
    const int edge = P(kEdge);
    const gfx::Rect place(box.x() + edge, box.y() + edge - 1, box.width() - 2 * edge, box.height() - 2 * edge + 1);
    painter.Fill(place, c.page);
    // (A tab of the last run has none of its own yet: its site's.)
    SkBitmap picture = tab.thumbnail;
    if (picture.drawsNothing() && !tab.ntp) {
      picture = SiteIcons::Get().PictureOf(tab.url);
    }
    if (tab.ntp) {
      const int size = P(56);
      DrawLogo(painter, gfx::Rect(place.x() + (place.width() - size) / 2, place.y() + P(44), size, size));
    } else if (!picture.drawsNothing()) {
      // The picture's top as wide as the card: what is lower is cut off.
      const int height = picture.height() * place.width() / picture.width(), shown = std::min(place.height(), height);
      painter.Image(picture, gfx::RectF(picture.width(), static_cast<float>(picture.height()) * shown / height),
                    gfx::Rect(place.x(), place.y(), place.width(), shown));
    }
    const int title = std::max(P(170), box.width() * 58 / 100), x = box.right() - title;
    DrawCardTitle(painter, gfx::Rect(x, box.y() + P(3), title - P(2), P(kCardTitleHeight - 3)));
    SiteIcons::Get().Draw(painter, tab.ntp ? std::string() : tab.url, 16, gfx::Rect(x + P(25), box.y() + P(3), P(16), P(27)));
    painter.Text(tab.Name(), {14, true}, front ? c.accent : c.text,
                 gfx::Rect(x + P(46), box.y() + P(3), title - P(46 + 38), P(27)));
    DrawIcon(painter, Icon::kClose, 13, c.field_icon, gfx::Rect(box.right() - P(38), box.y(), P(34), P(33)), c.icon_light);
  }

  int IndexAt(const gfx::Point& at) const {
    for (int i = static_cast<int>(Browser::Get().tabs().size()); i-- > 0;) {
      if (gfx::Rect(left_, TopOf(i), card_.width(), card_.height()).Contains(at)) {
        return i;
      }
    }
    return -1;
  }
  gfx::Rect CrossOf(int index) const {
    return gfx::Rect(left_ + card_.width() - P(46), TopOf(index) - P(6), P(52), P(46));
  }
  void Move(int dx) {
    moved_ = dx;
    if (moving_ >= 0) {
      Redraw(gfx::Rect(0, TopOf(moving_) - P(kShadow), width(), card_.height() + P(kShadow)));
    }
  }
  void Return() {
    const int from = moved_;
    animation_.Run(180, [this, from](float t) { Move(static_cast<int>(from * (1 - t))); });
  }
  void ThrowOut(Tab* tab, bool right) {
    const int from = moved_, to = (right ? 1 : -1) * card_.width() * 12 / 10;
    animation_.Run(170, [this, from, to](float t) { Move(from + static_cast<int>((to - from) * t)); },
                   [weak = tab->weak.GetWeakPtr()] {
                     Later(0, [weak] {
                       if (weak) {
                         Browser::Get().CloseTab(weak.get());
                       }
                     });
                   });
  }

  std::function<void()> changed_;
  gfx::Size card_;
  int down_ = 1, left_ = 0;
  int moving_ = -1, moved_ = 0;
  bool pressed_ = false, down_at_cross_ = false, sideways_ = false;
  gfx::Point from_, last_;
  base::TimeTicks last_time_;
  float speed_ = 0;
  Animation animation_;
};

class StackButton : public Button {
 public:
  enum Kind { kAdd, kCloseAll, kDone };
  explicit StackButton(Kind kind) : kind_(kind) {}
  void Draw(Painter& painter) override {
    const SkColor white = pressed() ? Rgb(0x9a9a9a) : SK_ColorWHITE;
    if (kind_ == kAdd) {
      DrawIcon(painter, Icon::kPlus, 20, white, gfx::Rect(P(12), 0, P(20), height()));
      const std::u16string text = L("New tab");
      const gfx::Rect box(P(38), 0, width() - P(40), height());
      painter.Text(text, Fitting(text, {16, true}, box.width(), 12), white, box);
    } else if (kind_ == kCloseAll) {
      painter.Text(L("Close all"), {14}, pressed() ? SK_ColorWHITE : Rgb(0xbfbfbf), bounds(), Align::kCenter);
    } else {
      DrawTabCount(painter, static_cast<int>(Browser::Get().tabs().size()), white, bounds());
    }
  }

 private:
  const Kind kind_;
};

class StackImpl : public TabStack {
 public:
  StackImpl() {
    set_opaque(true);
    scroller_ = Make<Scroller>();
    scroller_->set_plain_ground(false);
    cards_ = scroller_->content()->Make<Cards>([] {});
    add_ = Make<StackButton>(StackButton::kAdd);
    add_->on_tap = [] { Browser::Get().NewTab(); };
    close_all_ = Make<StackButton>(StackButton::kCloseAll);
    close_all_->on_tap = [] { Browser::Get().CloseAllTabs(); };
    done_ = Make<StackButton>(StackButton::kDone);
    done_->on_tap = [] { Browser::Get().SelectTab(Browser::Get().selected()); };
  }

  void Reload() override {
    cards_->Reset();
    Layout();
    Redraw();
  }

  void Draw(Painter& painter) override { DrawStack(painter, bounds()); }
  bool TouchDown(const gfx::Point& at) override { return true; }

  void Layout() override {
    if (width() <= 0) {
      return;
    }
    const int bar = P(kBar), room = height() - bar, count = static_cast<int>(Browser::Get().tabs().size());
    done_->SetFrame(gfx::Rect(width() - P(48), 0, P(48), bar));
    const int all = std::max(P(70), std::min(P(110), TextWidth(L("Close all"), {14}) + P(12)));
    close_all_->SetFrame(gfx::Rect(width() - P(48) - all, 0, all, bar));
    add_->SetFrame(gfx::Rect(0, 0, std::min(width() - P(50) - all, TextWidth(L("New tab"), {16, true}) + P(50)), bar));
    scroller_->SetFrame(gfx::Rect(0, bar, width(), room));
    if (!count) {
      return;
    }
    const int card = std::min(width() - P(20), P(560));
    // (No higher than a page's picture is at this width.)
    const int high = std::min(card * (height() - P(kToolbarHeight)) / width() + 2 * P(kEdge),
                              std::max(P(kMostDown), room * 86 / 100));
    const int down = std::max(P(kLeastDown), std::min(P(kMostDown), (room - P(90)) / std::min(count, 4)));
    const int whole = P(kShadow) + (count - 1) * down + high + P(10);
    scroller_->SetContentHeight(whole);
    cards_->SetFrame(gfx::Rect(0, 0, width(), std::max(whole, room)));
    cards_->Place(card, high, down);
    if (!placed_) {
      placed_ = true;
      for (int i = 0; i < count; ++i) {
        if (Browser::Get().tabs()[i].get() == Browser::Get().selected()) {
          scroller_->ScrollTo(cards_->TopOf(i) - room / 3);
        }
      }
    }
  }

 private:
  raw_ptr<Scroller> scroller_;
  raw_ptr<Cards> cards_;
  raw_ptr<StackButton> add_, close_all_, done_;
  bool placed_ = false;
};

}  // namespace

std::unique_ptr<TabStack> MakeTabStack() {
  return std::make_unique<StackImpl>();
}

}  // namespace venetium
