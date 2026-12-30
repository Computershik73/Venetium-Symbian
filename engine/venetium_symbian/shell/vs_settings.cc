// Copyright 2026 The Venetium-symbian Authors. GPL-3.0 (see LICENSE).
//
// The settings, "Clear browsing data", the log and "About Venetium" (the iOS
// port's vi_settings.mm).

#include <algorithm>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "base/files/file_util.h"
#include "base/functional/bind.h"
#include "base/memory/weak_ptr.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_split.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/thread_pool.h"
#include "base/version_info/version_info.h"
#include "content/public/browser/browser_context.h"
#include "third_party/icu/source/common/unicode/locid.h"
#include "third_party/icu/source/common/unicode/unistr.h"
#include "venetium_symbian/shell/vs_ad_block.h"
#include "venetium_symbian/shell/vs_browser.h"
#include "venetium_symbian/shell/vs_disks.h"
#include "venetium_symbian/shell/vs_look.h"
#include "venetium_symbian/shell/vs_sheet.h"
#include "venetium_symbian/shell/vs_store.h"
#include "venetium_symbian/shell/vs_strings.h"
#include "venetium_symbian/shell/vs_update.h"

namespace venetium {

namespace {

std::u16string Wide(const std::string& text) {
  return base::UTF8ToUTF16(text);
}

std::u16string Percent(int value) {
  return base::NumberToString16(value) + u"%";
}

Item Opens(const std::u16string& title, const std::u16string& detail, Action tap) {
  Item item;
  item.kind = Item::kOpens;
  item.title = title;
  item.detail = detail;
  item.tap = std::move(tap);
  return item;
}

Item Check(const std::u16string& title, bool on, Action tap) {
  Item item;
  item.kind = Item::kCheck;
  item.title = title;
  item.on = on;
  item.tap = std::move(tap);
  return item;
}

// A page of the settings: a list of groups that knows its sheet.
class SettingsPage : public GroupList {
 public:
  raw_ptr<Sheet> sheet = nullptr;
  base::WeakPtrFactory<SettingsPage> weak{this};
  base::CallbackListSubscription updates;  // "About Venetium" tells how far one is
};

SettingsPage* Open(Sheet* sheet, const std::u16string& title, std::function<void(SettingsPage*, GroupList&)> fill) {
  auto page = std::make_unique<SettingsPage>();
  SettingsPage* raw = page.get();
  raw->sheet = sheet;
  sheet->Push(title, std::move(page));
  raw->Fill([raw, fill = std::move(fill)](GroupList& list) { fill(raw, list); });
  return raw;
}

// ---- the search engine ---------------------------------------------------------------------------------------

void OpenSearchEngines(Sheet* sheet) {
  Open(sheet, L("Search engine"), [](SettingsPage* page, GroupList& list) {
    list.Header(std::u16string());
    int index = 0;
    for (const std::string& name : Store::SearchEngines()) {
      list.Add(Check(Wide(name), index == Store::Get().search_engine(), [page, index] {
        Store::Get().set_search_engine(index);
        page->sheet->Pop();
      }));
      ++index;
    }
  });
}

// ---- the home page ---------------------------------------------------------------------------------------------

// The new tab page, the page one is on, or an address typed in.
class HomePage : public GroupList {
 public:
  HomePage() {
    field_ = content()->Make<Field>(Font{16}, Colors().text, Colors().menu);
    field_->address = true;
    field_->placeholder = L("Web address");
    field_->placeholder_color = Colors().placeholder;
    field_->text = Wide(Store::Get().home_page());
    field_->on_enter = [this] {
      field_->End();
      Keep();
    };
    field_->on_end = [this] { Keep(); };
  }
  ~HomePage() override { Store::Get().set_home_page(base::UTF16ToUTF8(field_->text)); }

  void Start() {
    Fill([this](GroupList& list) {
      const Tab* tab = Browser::Get().selected();
      const std::string current = tab && tab->HasPage() && tab->url.starts_with("http") ? tab->url : std::string();
      const std::string home = Store::Get().home_page();
      list.Header(std::u16string());
      list.Add(Check(L("New tab page"), home.empty(), [this] { Choose(std::string()); }));
      Item here = Check(L("This page"), !current.empty() && home == current, [this, current] { Choose(current); });
      here.detail = Wide(HostOf(current));
      here.dim = current.empty();
      list.Add(here);
      list.Add(Item());
      list.Footer(L("The Home button opens it."));
    });
  }
  void Layout() override {
    GroupList::Layout();
    gfx::Rect box = FrameOf(2);
    box.Inset(gfx::Insets::VH(P(8), P(22)));
    if (!box.IsEmpty()) {
      field_->SetFrame(box);
    }
  }

 private:
  void Choose(const std::string& url) {
    field_->End();
    field_->text = Wide(url);
    Keep();
  }
  void Keep() {
    Store::Get().set_home_page(base::UTF16ToUTF8(field_->text));
    Refill();
    field_->Redraw();
  }
  raw_ptr<Field> field_;
};

// ---- the language ------------------------------------------------------------------------------------------------

// A language's name in the interface's.
std::u16string NameOf(const std::string& code) {
  icu::UnicodeString name;
  icu::Locale(code.c_str()).getDisplayName(icu::Locale(CurrentLanguage().c_str()), name);
  return std::u16string(name.getBuffer(), static_cast<size_t>(name.length()));
}

void OpenLanguages(Sheet* sheet) {
  Open(sheet, L("Language"), [](SettingsPage* page, GroupList& list) {
    auto choose = [page](const std::string& code) {
      return [page, code] {
        SetChosenLanguage(code);
        page->sheet->Close();
        Browser::Get().ApplyLanguage();
        // (The settings again, in their new words.)
        OpenSettings();
      };
    };
    const std::string chosen = ChosenLanguage();
    list.Header(std::u16string());
    Item automatic = Check(L("Automatic"), chosen.empty(), choose(std::string()));
    automatic.detail = Wide(LanguageName(SystemLanguage()));
    list.Add(automatic);
    list.Footer(L("The system's language, if Venetium has it."));
    list.Header(std::u16string());
    for (const auto& [code, name] : Languages()) {
      Item item = Check(Wide(name), chosen == code, choose(code));
      const std::u16string ours = NameOf(code);
      item.detail = ours == item.title ? std::u16string() : ours;
      list.Add(item);
    }
    list.Footer(L("Venetium's words, and the language websites are asked for."));
  });
}

// ---- the pages' zoom ------------------------------------------------------------------------------------------------

void OpenZoom(Sheet* sheet) {
  Open(sheet, L("Page zoom"), [](SettingsPage* page, GroupList& list) {
    list.Header(std::u16string());
    for (int zoom : Store::ZoomChoices()) {
      list.Add(Check(Percent(zoom), zoom == Store::Get().page_zoom(), [page, zoom] {
        Store::Get().set_page_zoom(zoom);
        Browser::Get().ApplyPageZoom();
        page->sheet->Pop();
      }));
    }
    list.Footer(L("How large pages are drawn: their text, pictures and layout."));
  });
}

// ---- clear browsing data ------------------------------------------------------------------------------------------------

// Chrome's: each of the three checked or not (as last time, all at first), then
// "Clear data".
void FillClearData(GroupList& list, Action done, GroupList* self) {
  static constexpr struct {
    const char* title;
    const char* below;
  } kWhat[] = {
      {"Browsing history", "Also the recent tabs"},
      {"Cookies and site data", "Signs you out of most sites"},
      {"Cached images and files", "Pages load slower the next time"},
  };
  list.Header(std::u16string());
  for (int i = 0; i < 3; ++i) {
    Item item = Check(L(UNSAFE_TODO(kWhat[i]).title), Store::Get().ClearChecked(i), [i, self] {
      Store::Get().SetClearChecked(i, !Store::Get().ClearChecked(i));
      self->Refill();
    });
    item.below = L(UNSAFE_TODO(kWhat[i]).below);
    list.Add(item);
  }
  list.Header(std::u16string());
  Item clear;
  clear.kind = Item::kButton;
  clear.title = L("Clear data");
  clear.tap = [done] {
    Store& store = Store::Get();
    const bool history = store.ClearChecked(0), site_data = store.ClearChecked(1), cache = store.ClearChecked(2);
    if (history || site_data || cache) {
      done();
      Browser::Get().ClearData(history, site_data, cache);
      Browser::Get().ShowNotice(L("Browsing data cleared"));
    }
  };
  list.Add(clear);
}

// ---- the disks: of what is downloaded, and of the cache -------------------------------------------------------------------------

std::u16string DiskChosen(const std::string& setting) {
  const std::string chosen = Store::Get().Kept(setting);
  if (chosen.size() == 1) {
    return DiskName(chosen[0]);
  }
  std::optional<VsDrive> drive = DriveFor(setting.c_str());
  return DiskName(setting == "download-disk" && drive ? drive->letter : 'C');
}

void OpenDisks(Sheet* sheet, const std::string& setting) {
  const bool cache = setting == "cache-disk";
  auto used = std::make_shared<int64_t>(-1);
  SettingsPage* page = Open(sheet, cache ? L("Disk for the cache") : L("Disk for downloads"),
                            [setting, cache, used](SettingsPage* page, GroupList& list) {
    const std::u16string chosen = DiskChosen(setting);
    list.Header(std::u16string());
    for (const VsDrive& drive : Drives()) {
      Item item = Check(DiskName(drive.letter), DiskName(drive.letter) == chosen, [page, setting, letter = drive.letter] {
        Store::Get().KeepNote(setting, std::string(1, letter));
        page->Refill();
      });
      item.detail = L("Free: %@", SizeText(drive.free, false));
      list.Add(item);
    }
    if (cache) {
      list.Footer((*used < 0 ? std::u16string() : L("The cache has %@ now.", SizeText(*used, true)) + u" ") +
                  L("Another disk is used when Venetium starts again; the old cache is deleted then."));
    }
  });
  content::BrowserContext* context = Browser::Get().context();
  if (cache && context) {
    base::ThreadPool::PostTaskAndReplyWithResult(
        FROM_HERE, {base::MayBlock(), base::TaskPriority::USER_VISIBLE},
        base::BindOnce(
            [](const base::FilePath& at) {
              return base::ComputeDirectorySize(at.Append("Cache")) + base::ComputeDirectorySize(at.Append("Code Cache"));
            },
            CacheFolder(context->GetPath())),
        base::BindOnce(
            [](base::WeakPtr<SettingsPage> page, std::shared_ptr<int64_t> used, int64_t bytes) {
              *used = bytes;
              if (page) {
                page->Refill();
              }
            },
            page->weak.GetWeakPtr(), used));
  }
}

// ---- certificate exceptions ------------------------------------------------------------------------------------------------

void OpenCertExceptions(Sheet* sheet) {
  Open(sheet, L("Certificate exceptions"), [](SettingsPage* page, GroupList& list) {
    const std::vector<std::string> sites = Store::Get().CertExceptions();
    list.Header(std::u16string());
    for (const std::string& site : sites) {
      Item item;
      item.title = u"*." + Wide(site);
      item.erase = [page, site] {
        Store::Get().RemoveCertException(site);
        page->Refill();
      };
      list.Add(item);
    }
    list.Footer(sites.empty()
                    ? L("None. A certificate error's page adds one: Advanced, then “Always trust”.")
                    : L("Their certificate errors are not shown: the site and all of its subdomains. Swipe one to remove it."));
  });
}

// ---- engine switches ------------------------------------------------------------------------------------------------------------

class Switches : public View {
 public:
  explicit Switches(Sheet* sheet) : sheet_(sheet) {
    set_opaque(true);
    field_ = Make<Field>(Font{14}, Colors().text, Colors().field);
    field_->address = true;
    field_->lines = true;
    field_->text = Wide(Store::Get().EngineFlags());
  }
  void Start() {
    sheet_->SetRight(L("Save"), [this] {
      Store::Get().SetEngineFlags(base::UTF16ToUTF8(field_->text));
      sheet_->Pop();
    }, true);
  }
  void Layout() override {
    const int note = TextHeight(Note(), {13}, width() - P(24)) + P(16);
    note_ = gfx::Rect(P(12), P(8), width() - P(24), note - P(16));
    field_->SetFrame(gfx::Rect(P(12), note + P(4), width() - P(24), std::max(P(40), height() - note - P(16))));
  }
  void Draw(Painter& painter) override {
    const Palette& c = Colors();
    painter.Fill(bounds(), c.menu);
    painter.Lines(Note(), {13}, c.secondary_text, note_);
    gfx::Rect box = field_->frame();
    box.Outset(P(4));
    DrawBox(painter, box, 4, c.field_edge_top, c.field_edge, c.field, c.field);
  }

 private:
  static std::u16string Note() {
    return L("One switch a line, as --enable-features=Name. Venetium reads them when it starts again.");
  }
  raw_ptr<Sheet> sheet_;
  raw_ptr<Field> field_;
  gfx::Rect note_;
};

// ---- the log ------------------------------------------------------------------------------------------------------------------------

// Its end; and it can be copied.
class LogView : public Scroller {
 public:
  LogView() : text_(Store::Get().LogTail(24 * 1024)) { lines_ = content()->Make<Lines>(); }
  const std::string& text() const { return text_; }
  void Layout() override {
    if (made_for_ != width() && width() > 0) {
      made_for_ = width();
      // (By the letters that surely have room: to shape so much text is slow.)
      const size_t most = std::max<size_t>(20, (width() - P(12)) * 10 / std::max(1, TextWidth(u"0000000000", {10})));
      std::vector<std::u16string> lines;
      for (std::string_view line : base::SplitStringPiece(text_, "\n", base::KEEP_WHITESPACE, base::SPLIT_WANT_NONEMPTY)) {
        const std::u16string wide = base::UTF8ToUTF16(line);
        for (size_t at = 0; at < wide.size(); at += most) {
          lines.push_back(wide.substr(at, most));
        }
      }
      lines_->Set(std::move(lines));
      Scroller::Layout();
      SetContentHeight(lines_->Height());
      lines_->SetFrame(gfx::Rect(0, 0, width(), std::max(height(), lines_->Height())));
      ScrollTo(MostOffset());
      return;
    }
    Scroller::Layout();
  }

 private:
  class Lines : public View {
   public:
    void Set(std::vector<std::u16string> lines) { lines_ = std::move(lines); }
    static int Row() { return P(14); }
    int Height() const { return static_cast<int>(lines_.size()) * Row() + P(12); }
    void Draw(Painter& painter) override {
      painter.Fill(bounds(), Colors().menu);
      int y = P(6);
      for (const std::u16string& line : lines_) {
        painter.Text(line, {10}, Colors().text, gfx::Rect(P(6), y, width(), Row()));
        y += Row();
      }
    }

   private:
    std::vector<std::u16string> lines_;
  };
  const std::string text_;
  raw_ptr<Lines> lines_;
  int made_for_ = 0;
};

void SetLogButton(Sheet* sheet, LogView* log) {
  sheet->SetRight(L("Copy"), [log] {
    CopyText(log->text());
    Browser::Get().ShowNotice(L("Log copied"));
  });
}

// ---- about ----------------------------------------------------------------------------------------------------------------------------

void FillAbout(GroupList& list, std::function<void()> leave) {
  const std::u16string what = L("Venetium is Chromium — the engine of Chrome — running on Symbian Anna and Belle.");
  const int width = list.width() - P(40), lines = TextHeight(what, {15}, width);
  list.Banner(P(74) + lines + P(6), [what, width, lines](Painter& painter, const gfx::Rect& box) {
    const Palette& c = Colors();
    painter.Text(u"Venetium", {38}, c.text, gfx::Rect(box.x(), box.y() + P(14), box.width(), P(52)), Align::kCenter);
    painter.Lines(what, {15}, c.secondary_text, gfx::Rect(box.x() + P(20), box.y() + P(72), width, lines), Align::kCenter);
  });
  auto link = [&list, &leave](const char* title, const std::string& url) {
    Item item;
    item.title = L(title);
    item.link = true;
    item.tap = [leave, url] {
      leave();
      Browser::Get().OpenInNewTabAndSelect(url);
    };
    list.Add(item);
  };
  list.Header(std::u16string());
  Item version;
  version.title = L("Version");
  version.detail = Wide(OwnVersion());
  list.Add(version);
  Item engine;
  engine.title = L("Engine");
  engine.detail = Wide(base::StrCat({"Chromium ", version_info::GetVersionNumber()}));
  list.Add(engine);
  list.Footer(L("The engine's version is Chromium's; the port's is Venetium's own."));

  // A newer version, or the search for one.
  list.Header(std::u16string());
  Item update;
  update.kind = Item::kButton;
  update.link = true;
  update.title = Updater::Get().Line();
  if (update.title.empty()) {
    update.title = L("Check for updates");
  }
  update.tap = [] { Updater::Get().GoOn(); };
  list.Add(update);

  list.Header(L("Ported to Symbian by Computershik"));
  link("Profile on 4pda", "https://4pda.to/forum/index.php?showuser=4458524");
  link("Telegram channel @cmplog", "https://t.me/cmplog");
  link("Donate (within the CIS for now)", "https://pay.cloudtips.ru/p/83821e32");
  list.Footer(L("Porting, building and debugging on the device. Outside the CIS and would like to help? Send a message to "
                "the Telegram channel."));

  list.Header(L("Thanks"));
  link("Venetium for Windows 10 Mobile on GitHub", "https://github.com/Computershik73/venetium-w10m");
  link("Venetium on GitHub", "https://github.com/hamed7ir/venetium");
  list.Footer(L("Venetium is Chromium 150 for Windows 10 on 32-bit ARM (Surface RT, Surface 2): the whole ARM32 port of the "
                "engine is hamed7ir's work. Venetium for Windows 10 Mobile is built on it, at hamed7ir's request, and "
                "Venetium for Symbian carries its name and its interface."));
}

// Again whenever there is more to tell of an update.
void FollowUpdates(SettingsPage* page) {
  page->updates = Updater::Get().Listen(base::BindRepeating(&GroupList::Refill, base::Unretained(page)));
}

// ---- the settings ------------------------------------------------------------------------------------------------------------------------

class SettingsList : public GroupList {
 public:
  void Start(Sheet* sheet) {
    sheet_ = sheet;
    Fill([this](GroupList& list) { FillAll(list); });
  }

 private:
  void Switch(GroupList& list, const std::u16string& title, bool on, std::function<void(bool)> set) {
    Item item;
    item.kind = Item::kSwitch;
    item.title = title;
    item.on = on;
    item.tap = [this, on, set = std::move(set)] {
      set(!on);
      Refill();
    };
    list.Add(item);
  }

  void FillAll(GroupList& list) {
    Store& store = Store::Get();
    list.Header(L("Basics"));
    list.Add(Opens(L("Search engine"), Wide(Store::SearchEngines()[store.search_engine()]),
                   [this] { OpenSearchEngines(sheet_); }));
    const std::string home = store.home_page();
    list.Add(Opens(L("Home page"),
                   home.empty()           ? L("New tab page")
                   : HostOf(home).empty() ? Wide(home)
                                          : Wide(HostOf(home)),
                   [this] {
                     auto page = std::make_unique<HomePage>();
                     HomePage* raw = page.get();
                     sheet_->Push(L("Home page"), std::move(page));
                     raw->Start();
                   }));
    list.Add(Opens(L("Language"), ChosenLanguage().empty() ? L("Automatic") : Wide(LanguageName(CurrentLanguage())),
                   [this] { OpenLanguages(sheet_); }));

    list.Header(L("Appearance"));
    Switch(list, L("Address bar at the bottom"), store.toolbar_at_bottom(), [](bool on) {
      Store::Get().set_toolbar_at_bottom(on);
      Browser::Get().ApplyToolbarSettings();
    });
    Switch(list, L("Hide the toolbar when scrolling"), store.hide_toolbar_on_scroll(), [](bool on) {
      Store::Get().set_hide_toolbar_on_scroll(on);
      Browser::Get().ApplyToolbarSettings();
    });
    Switch(list, L("Black theme"), store.dark_theme(), [](bool on) {
      Store::Get().set_dark_theme(on);
      Browser::Get().ApplyTheme();
    });
    list.Add(Opens(L("Page zoom"), Percent(store.page_zoom()), [this] { OpenZoom(sheet_); }));

    list.Header(L("Site settings"));
    Switch(list, L("Block ads and trackers"), store.ad_block(), [](bool on) {
      Store::Get().set_ad_block(on);
      Browser::Get().ApplyAdBlock();
    });
    Switch(list, L("Block pop-ups"), store.block_popups(), [](bool on) { Store::Get().set_block_popups(on); });
    Switch(list, L("JavaScript"), store.javascript(), [](bool on) {
      Store::Get().set_javascript(on);
      Browser::Get().ApplySiteSettings();
    });
    Switch(list, L("Images"), store.images(), [](bool on) {
      Store::Get().set_images(on);
      Browser::Get().ApplySiteSettings();
    });
    Switch(list, L("Desktop site by default"), store.desktop_by_default(),
           [](bool on) { Store::Get().set_desktop_by_default(on); });
    list.Footer(L("Ads and trackers are blocked with EasyList and EasyPrivacy, on every site unless the menu's “Block ads” is "
                  "off for it. Blocked since Venetium started: %d.",
                  base::NumberToString16(AdsBlocked())));

    list.Header(L("Privacy"));
    list.Add(Opens(L("Clear browsing data"), std::u16string(), [this] {
      Open(sheet_, L("Clear browsing data"),
           [](SettingsPage* page, GroupList& list) { FillClearData(list, [page] { page->sheet->Pop(); }, page); });
    }));
    list.Add(Opens(L("Certificate exceptions"), base::NumberToString16(store.CertExceptions().size()),
                   [this] { OpenCertExceptions(sheet_); }));

    list.Header(L("Storage"));
    list.Add(Opens(L("Disk for downloads"), DiskChosen("download-disk"), [this] { OpenDisks(sheet_, "download-disk"); }));
    list.Add(Opens(L("Disk for the cache"), DiskChosen("cache-disk"), [this] { OpenDisks(sheet_, "cache-disk"); }));

    list.Header(L("Engine"));
    Switch(list, L("JavaScript JIT"), !store.HasEngineFile("jitless"),
           [](bool on) { Store::Get().SetEngineFile("jitless", !on); });
    Switch(list, L("Hardware graphics"), !store.HasEngineFile("nogpu"),
           [](bool on) { Store::Get().SetEngineFile("nogpu", !on); });
    list.Add(Opens(L("Engine switches"), std::u16string(), [this] {
      auto page = std::make_unique<Switches>(sheet_);
      Switches* raw = page.get();
      sheet_->Push(L("Engine switches"), std::move(page));
      raw->Start();
    }));
    list.Add(Opens(L("Log"), std::u16string(), [this] {
      auto page = std::make_unique<LogView>();
      LogView* raw = page.get();
      sheet_->Push(L("Log"), std::move(page));
      SetLogButton(sheet_, raw);
    }));
    list.Footer(L("These take effect when Venetium starts again."));

    list.Header(L("About"));
    list.Add(Opens(L("About Venetium"), Wide(OwnVersion()), [this] {
      FollowUpdates(Open(sheet_, L("About Venetium"), [](SettingsPage* page, GroupList& list) {
        FillAbout(list, [page] { page->sheet->Close(); });
      }));
    }));
  }

  raw_ptr<Sheet> sheet_ = nullptr;
};

}  // namespace

void OpenSettings() {
  auto list = std::make_unique<SettingsList>();
  SettingsList* raw = list.get();
  raw->Start(Sheet::Open(L("Settings"), std::move(list), L("Done"), /*leave_at_right=*/true));
}

void OpenClearData() {
  auto list = std::make_unique<SettingsPage>();
  SettingsPage* raw = list.get();
  raw->sheet = Sheet::Open(L("Clear browsing data"), std::move(list), L("Cancel"));
  raw->Fill([raw](GroupList& list) { FillClearData(list, [raw] { raw->sheet->Close(); }, raw); });
}

void OpenAbout() {
  auto list = std::make_unique<SettingsPage>();
  SettingsPage* raw = list.get();
  raw->sheet = Sheet::Open(L("About Venetium"), std::move(list), L("Done"));
  raw->Fill([raw](GroupList& list) { FillAbout(list, [raw] { raw->sheet->Close(); }); });
  FollowUpdates(raw);
}

void OpenLog() {
  auto log = std::make_unique<LogView>();
  LogView* raw = log.get();
  SetLogButton(Sheet::Open(L("Log"), std::move(log), L("Done")), raw);
}

}  // namespace venetium
