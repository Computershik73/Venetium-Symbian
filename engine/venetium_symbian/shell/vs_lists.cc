// Copyright 2026 The Venetium-symbian Authors. GPL-3.0 (see LICENSE).
//
// The history by days, the bookmarks, the tabs closed lately (the iOS port's
// vi_browser_lists.mm).

#include <time.h>

#include <algorithm>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "base/strings/utf_string_conversions.h"
#include "third_party/icu/source/i18n/unicode/datefmt.h"
#include "third_party/icu/source/i18n/unicode/smpdtfmt.h"
#include "url/gurl.h"
#include "venetium_symbian/shell/vs_browser.h"
#include "venetium_symbian/shell/vs_look.h"
#include "venetium_symbian/shell/vs_sheet.h"
#include "venetium_symbian/shell/vs_site_icons.h"
#include "venetium_symbian/shell/vs_store.h"
#include "venetium_symbian/shell/vs_strings.h"

namespace venetium {

namespace {

constexpr float kRow = 48, kHead = 30;

Row HeadRow(const std::u16string& text) {
  Row row;
  row.height = P(kHead);
  row.draw = [text](Painter& painter, const gfx::Rect& box, bool) {
    DrawCardHead(painter, box);
    painter.Text(text, {14, true}, Colors().text, gfx::Rect(box.x() + P(12), box.y(), box.width() - P(24), box.height()));
  };
  return row;
}

int DayOf(double time) {
  const time_t t = static_cast<time_t>(time);
  tm local = {};
  localtime_r(&t, &local);
  return local.tm_year * 366 + local.tm_yday;
}

}  // namespace

void DrawPageRow(Painter& painter, const gfx::Rect& box, const std::string& url, const std::u16string& title, bool pressed,
                 SkColor ground, SkColor line) {
  const Palette& c = Colors();
  painter.Fill(box, pressed ? c.highlight : ground);
  SiteIcons::Get().Draw(painter, url, 16, gfx::Rect(box.x() + P(10), box.y(), P(16), box.height()));
  const int left = box.x() + P(36), width = box.right() - left - P(10), middle = box.y() + box.height() / 2;
  painter.Text(title, {15}, c.text, gfx::Rect(left, middle - P(19), width, P(20)));
  painter.Text(DisplayUrl(url), {12}, c.link, gfx::Rect(left, middle + P(1), width, P(16)));
  painter.Fill(gfx::Rect(box.x(), box.bottom() - 1, box.width(), 1), line);
}

void FillPageRows(Table* table, const std::vector<Page>& pages, bool days, const std::u16string& none, SkColor ground,
                  std::function<void(const std::string&)> tap, std::function<void(const std::string&)> erase) {
  std::vector<Row> rows;
  if (pages.empty()) {
    rows.push_back(HeadRow(none));
    table->SetRows(std::move(rows));
    return;
  }
  // (The days in the interface's language.)
  std::unique_ptr<icu::DateFormat> format;
  if (days) {
    format.reset(icu::DateFormat::createDateInstance(icu::DateFormat::kLong, icu::Locale(CurrentLanguage().c_str())));
  }
  auto all = std::make_shared<std::vector<Page>>(pages);
  const SkColor line = Colors().dark ? Colors().divider : Rgb(0xe4e4e4);
  int day = -1;
  for (size_t i = 0; i < all->size(); ++i) {
    if (days) {
      const int its = DayOf((*all)[i].time);
      if (its != day) {
        day = its;
        std::u16string text;
        if (format) {
          icu::UnicodeString made;
          format->format((*all)[i].time * 1000, made);
          text = std::u16string(made.getBuffer(), static_cast<size_t>(made.length()));
        }
        rows.push_back(HeadRow(text));
      }
    }
    Row row;
    row.height = P(kRow);
    row.draw = [all, i, ground, line](Painter& painter, const gfx::Rect& box, bool pressed) {
      DrawPageRow(painter, box, (*all)[i].url, (*all)[i].Name(), pressed, ground, line);
    };
    row.tap = [all, i, tap] { tap((*all)[i].url); };
    row.erase = [all, i, erase] {
      const std::string url = (*all)[i].url;
      erase(url);
    };
    rows.push_back(std::move(row));
  }
  table->SetRows(std::move(rows));
}

namespace {

enum class Kind { kHistory, kBookmarks, kRecent };

class PageList : public Table {
 public:
  explicit PageList(Kind kind) : kind_(kind) { set_background(Colors().dark ? Colors().ground : Colors().menu); }
  void set_sheet(Sheet* sheet) { sheet_ = sheet; }

  void Fill() {
    Store& store = Store::Get();
    const std::vector<Page>& pages = kind_ == Kind::kHistory     ? store.history()
                                     : kind_ == Kind::kBookmarks ? store.bookmarks()
                                                                 : store.closed();
    FillPageRows(
        this, pages, kind_ == Kind::kHistory,
        kind_ == Kind::kHistory     ? L("No pages visited yet")
        : kind_ == Kind::kBookmarks ? L("No bookmarks yet")
                                    : L("No tabs closed lately"),
        Colors().menu,
        [this](const std::string& url) {
          const bool reopen = kind_ == Kind::kRecent;
          sheet_->Close();
          // (A closed tab opens as a tab again.)
          if (reopen) {
            Browser::Get().OpenRecentTab(url);
          } else {
            Browser::Get().NavigateToText(base::UTF8ToUTF16(url));
          }
        },
        [this](const std::string& url) {
          Store& store = Store::Get();
          switch (kind_) {
            case Kind::kHistory:
              store.RemoveFromHistory(url);
              break;
            case Kind::kBookmarks:
              store.RemoveBookmark(url);
              break;
            case Kind::kRecent:
              store.RemoveClosed(url);
              break;
          }
          Fill();
        });
    if (sheet_ && kind_ != Kind::kBookmarks) {
      sheet_->EnableRight(!pages.empty());
    }
  }

  void Clear() {
    const bool history = kind_ == Kind::kHistory;
    Ask(history ? L("Clear the history?") : L("Clear the list of recent tabs?"), std::u16string(),
        {{L("Cancel"), {}},
         {history ? L("Clear history") : L("Clear"),
          [this, history] {
            history ? Store::Get().ClearHistory() : Store::Get().ClearClosed();
            Fill();
          },
          true}});
  }

  void Layout() override {
    Table::Layout();
    if (sheet_ && made_for_ != width() && width() > 0) {
      made_for_ = width();
      Fill();
    }
  }

 private:
  const Kind kind_;
  raw_ptr<Sheet> sheet_ = nullptr;
  int made_for_ = 0;
};

void OpenList(Kind kind, const std::u16string& title) {
  auto list = std::make_unique<PageList>(kind);
  PageList* raw = list.get();
  Sheet* sheet = Sheet::Open(title, std::move(list), L("Done"));
  raw->set_sheet(sheet);
  if (kind != Kind::kBookmarks) {
    sheet->SetRight(L("Clear"), [raw] { raw->Clear(); });
  }
  raw->LayoutNow();
}

}  // namespace

void OpenHistory() {
  OpenList(Kind::kHistory, L("History"));
}

void OpenBookmarks() {
  OpenList(Kind::kBookmarks, L("Bookmarks"));
}

void OpenRecentTabs() {
  OpenList(Kind::kRecent, L("Recent tabs"));
}

}  // namespace venetium
