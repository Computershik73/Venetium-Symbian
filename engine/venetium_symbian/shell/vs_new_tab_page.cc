// Copyright 2026 The Venetium-symbian Authors. GPL-3.0 (see LICENSE).
//
// The new tab page (the iOS port's vi_new_tab_page.mm): the sites visited most as
// tiles, the tabs closed lately, the bookmarks and the history, and a bar with
// Venetium's name that chooses between them.

#include <algorithm>
#include <utility>

#include "base/i18n/case_conversion.h"
#include "base/strings/utf_string_conversions.h"
#include "url/gurl.h"
#include "venetium_symbian/shell/vs_browser.h"
#include "venetium_symbian/shell/vs_look.h"
#include "venetium_symbian/shell/vs_site_icons.h"
#include "venetium_symbian/shell/vs_store.h"
#include "venetium_symbian/shell/vs_strings.h"

namespace venetium {

namespace {

constexpr float kBarHeight = 45, kIcon = 16;
constexpr int kPanels = 3;

// The tiles' places in a window |width| wide.
struct Tiles {
  explicit Tiles(int width) {
    const bool wide = width >= P(460);
    columns = wide ? 4 : 2;
    rows = wide ? 2 : 3;
    margin = wide ? P(20) : static_cast<int>(width * 0.09f);
    const int gap = wide ? P(20) : static_cast<int>(width * 0.13f);
    tile_width = (width - 2 * margin - (columns - 1) * gap) / columns;
    tile_height = tile_width * 2 / 3;
    across = tile_width + gap;
    down = tile_height + P(38);
    top = P(18);
  }
  gfx::Rect At(int i) const {
    return gfx::Rect(margin + (i % columns) * across, top + (i / columns) * down, tile_width, down);
  }
  int Bottom() const { return top + rows * down; }
  int columns, rows, margin, tile_width, tile_height, across, down, top;
};

std::u16string HostToShow(const std::string& url) {
  std::string host = HostOf(url);
  if (host.starts_with("m.")) {
    host.erase(0, 2);
  }
  return base::UTF8ToUTF16(host.empty() ? url : host);
}

// A site: the picture of its page, or its icon in large, or its letter, on a box;
// under it its icon and its name. Without a site it is an empty box.
class Tile : public Button {
 public:
  Tile(const Page* page, int face) : face_(face) {
    if (page) {
      url_ = page->url;
      name_ = page->Name();
    } else {
      SetEnabled(false);
    }
  }
  void Draw(Painter& painter) override {
    const Palette& c = Colors();
    const gfx::Rect box(width(), face_);
    DrawTile(painter, box, url_.empty());
    if (url_.empty()) {
      return;
    }
    gfx::Rect in = box;
    in.Inset(1);
    SiteIcons& icons = SiteIcons::Get();
    const float alpha = pressed() ? 0.6f : 1;
    const SkBitmap picture = icons.PictureOf(url_);
    if (!picture.drawsNothing()) {
      // (Its top, as wide as the tile.)
      const float part = std::min(1.f, static_cast<float>(in.height()) * picture.width() / in.width() / picture.height());
      painter.Image(picture, gfx::RectF(picture.width(), picture.height() * part), in, alpha);
    } else if (const SkBitmap icon = icons.IconOf(url_); !icon.drawsNothing()) {
      // (A small one is not blown up to where it is a few squares.)
      icons.Draw(painter, url_, std::min(36.f, std::max(24.f, 1.5f * icon.width() / PointScale())), in);
    } else {
      const std::u16string host = HostToShow(url_);
      painter.Text(host.empty() ? u"?" : base::i18n::ToUpper(host.substr(0, 1)), {34}, WithAlpha(c.field_icon, alpha), in,
                   Align::kCenter);
    }
    // (The icon and the name together in the middle.)
    const Font font = {13};
    const int most = width() - P(kIcon + 5), text = std::min(most, TextWidth(name_, font) + 1);
    const int left = (width() - text - P(kIcon + 5)) / 2, y = face_ + P(7);
    icons.Draw(painter, url_, kIcon, gfx::Rect(left, y, P(kIcon), P(20)));
    painter.Text(name_, font, c.dark ? c.text : Rgb(0x555555), gfx::Rect(left + P(kIcon + 5), y, text, P(20)));
  }

 private:
  const int face_;
  std::string url_;
  std::u16string name_;
};

class ClosedTab : public Button {
 public:
  explicit ClosedTab(const Page& page) : url_(page.url), name_(page.Name()) {}
  void Draw(Painter& painter) override {
    const Palette& c = Colors();
    if (pressed()) {
      painter.Fill(bounds(), c.highlight);
    }
    SiteIcons::Get().Draw(painter, url_, kIcon, gfx::Rect(P(10), 0, P(kIcon), height()));
    painter.Text(name_, {13}, c.dark ? c.text : Rgb(0x444444), gfx::Rect(P(32), 0, width() - P(42), height()));
  }

 private:
  const std::string url_;
  const std::u16string name_;
};

class TileBox : public View {
 public:
  void Draw(Painter& painter) override { DrawTile(painter, bounds(), false); }
};

class PanelButton : public Button {
 public:
  explicit PanelButton(Icon icon) : icon_(icon) {}
  void SetChosen(bool chosen) {
    if (chosen != chosen_) {
      chosen_ = chosen;
      Redraw();
    }
  }
  void Draw(Painter& painter) override {
    const Palette& c = Colors();
    if (chosen_ || pressed()) {
      painter.Fill(gfx::Rect(0, 1, width(), height() - 1), chosen_ ? c.chosen : c.highlight);
    }
    if (chosen_) {
      painter.Fill(gfx::Rect(width(), P(3)), c.accent);
    }
    DrawIcon(painter, icon_, 24, c.icon, bounds());
  }

 private:
  const Icon icon_;
  bool chosen_ = false;
};

class NameBar : public View {
 public:
  NameBar() { set_opaque(true); }
  void Draw(Painter& painter) override {
    const Palette& c = Colors();
    painter.Fill(bounds(), c.page_bar);
    painter.Fill(gfx::Rect(width(), 1), c.page_bar_edge);
    DrawLogo(painter, gfx::Rect(P(10), (height() - P(22)) / 2, P(22), P(22)));
    const gfx::Rect box(P(38), 0, P(84), height());
    painter.Text(u"venetium", Fitting(u"venetium", {19}, box.width(), 14), c.secondary_text, box);
  }
  bool TouchDown(const gfx::Point& at) override { return true; }
};

class PageImpl : public NewTabPage {
 public:
  PageImpl() {
    set_opaque(true);
    most_ = Make<Scroller>();
    list_ = Make<Table>();
    list_->SetHidden(true);
    bar_ = Make<NameBar>();
    static constexpr Icon kIcons[] = {Icon::kGrid, Icon::kStarFilled, Icon::kClock};
    for (int i = 0; i < kPanels; ++i) {
      PanelButton* button = bar_->Make<PanelButton>(UNSAFE_TODO(kIcons[i]));
      button->on_tap = [this, i] { ShowPanel(i); };
      buttons_.push_back(button);
    }
    buttons_[0]->SetChosen(true);
  }

  void Reload() override {
    if (hidden() || width() <= 0) {
      return;
    }
    if (panel_ == 0) {
      FillTiles();
    } else {
      FillList();
    }
    Redraw();
  }

  void GiveBack() override {
    if (most_->content()->children().empty() && !list_->row_count()) {
      return;
    }
    most_->content()->RemoveAll();
    list_->SetRows({});
    SiteIcons::Get().ForgetPictures();
  }

  void ShowPanel(int panel) override {
    if (panel < 0 || panel >= kPanels) {
      return;
    }
    panel_ = panel;
    for (int i = 0; i < kPanels; ++i) {
      buttons_[i]->SetChosen(i == panel);
    }
    most_->SetHidden(panel_ != 0);
    list_->SetHidden(panel_ == 0);
    list_->ScrollTo(0);
    Reload();
  }

  void Draw(Painter& painter) override { painter.Fill(bounds(), Colors().page); }

  void Layout() override {
    const int bar = P(kBarHeight), room = std::max(0, height() - bar);
    most_->SetFrame(gfx::Rect(0, 0, width(), room));
    list_->SetFrame(gfx::Rect(0, 0, width(), room));
    bar_->SetFrame(gfx::Rect(0, room, width(), bar));
    const int button = std::min(P(72), (width() - P(125)) / kPanels);
    int x = width() - kPanels * button;
    for (PanelButton* one : buttons_) {
      one->SetFrame(gfx::Rect(x, 0, button, bar));
      x += button;
    }
    Reload();
  }

 private:
  void FillTiles() {
    View* content = most_->content();
    content->RemoveAll();
    const Tiles tiles(width());
    const int count = tiles.columns * tiles.rows;
    const std::vector<Page> pages = Store::Get().MostVisited(count);
    std::vector<std::string> urls;
    for (int i = 0; i < count; ++i) {
      const Page* page = i < static_cast<int>(pages.size()) ? &pages[i] : nullptr;
      Tile* tile = content->Make<Tile>(page, tiles.tile_height);
      tile->SetFrame(tiles.At(i));
      if (!page) {
        continue;
      }
      urls.push_back(page->url);
      tile->on_tap = [url = page->url] { Browser::Get().NavigateToText(base::UTF8ToUTF16(url)); };
      tile->on_hold = [this, tile, url = page->url] {
        const gfx::Point at = tile->OriginInWindow() + gfx::Vector2d(tile->width() / 2, tile->height() / 3);
        Browser::Get().ShowContextMenu(at, HostToShow(url),
                                       {{L("Open in new tab"), [url] { Browser::Get().OpenInNewTab(GURL(url)); }},
                                        {L("Delete"), [this, url] {
                                           Store::Get().HideFromMostVisited(url);
                                           Reload();
                                         }}});
      };
    }
    int y = tiles.Bottom() + P(6);
    const std::vector<Page>& closed = Store::Get().closed();
    if (!closed.empty()) {
      Label* title = content->Make<Label>(Font{15, true}, Colors().secondary_text);
      title->SetText(L("Recently closed"));
      const int wide = width() - 2 * tiles.margin;
      title->SetFrame(gfx::Rect(tiles.margin, y, wide, P(20)));
      y += P(32);
      const int rows = std::min<int>(5, closed.size()), row = P(40);
      TileBox* box = content->Make<TileBox>();
      box->SetFrame(gfx::Rect(tiles.margin, y, wide, rows * row));
      for (int i = 0; i < rows; ++i) {
        ClosedTab* tab = content->Make<ClosedTab>(closed[i]);
        tab->SetFrame(gfx::Rect(tiles.margin + 1, y + (i ? 0 : 1), wide - 2, row - (i ? 0 : 1) - (i == rows - 1)));
        tab->on_tap = [url = closed[i].url] { Browser::Get().OpenRecentTab(url); };
        y += row;
      }
      y += P(20);
    }
    most_->SetContentHeight(y);
    Browser::Get().FetchIconsOf(urls);
  }

  void FillList() {
    const bool bookmarks = panel_ == 1;
    Store& store = Store::Get();
    list_->set_background(Colors().page);
    FillPageRows(
        list_, bookmarks ? store.bookmarks() : store.history(), !bookmarks,
        bookmarks ? L("No bookmarks yet") : L("No pages visited yet"), Colors().page,
        [](const std::string& url) { Browser::Get().NavigateToText(base::UTF8ToUTF16(url)); },
        [this, bookmarks](const std::string& url) {
          bookmarks ? Store::Get().RemoveBookmark(url) : Store::Get().RemoveFromHistory(url);
          FillList();
        });
  }

  raw_ptr<Scroller> most_;
  raw_ptr<Table> list_;
  raw_ptr<NameBar> bar_;
  std::vector<raw_ptr<PanelButton>> buttons_;
  int panel_ = 0;
};

}  // namespace

std::unique_ptr<NewTabPage> MakeNewTabPage() {
  return std::make_unique<PageImpl>();
}

}  // namespace venetium
