// Copyright 2026 The Venetium-symbian Authors. GPL-3.0 (see LICENSE).
//
// Venetium's interface, that of the iOS port on a phone (its vi_browser.mm): a
// toolbar with Back, the address, the menu and the number of tabs, which leads
// to them as a stack of cards; the address bar takes words too, which are a
// search, and has suggestions under it; a new tab page; lists and settings over
// it all.
//
// content_shell's windows (content::Shell, a WebContents each) are its tabs. A
// tab that is not in front has its page closed where there is little memory,
// keeping its address, title and picture, and opened again when it is chosen.
// One more window, blank and never shown, keeps content_shell from quitting.
#ifndef VENETIUM_SYMBIAN_SHELL_VS_BROWSER_H_
#define VENETIUM_SYMBIAN_SHELL_VS_BROWSER_H_

#include <memory>
#include <set>
#include <string>
#include <vector>

#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/no_destructor.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "url/gurl.h"
#include "venetium_symbian/shell/vs_ui.h"

namespace content {
class BrowserContext;
class Shell;
class WebContents;
}  // namespace content

namespace venetium {

class TabObserver;

struct Tab {
  Tab();
  ~Tab();
  std::u16string Name() const;
  // It shows a page of the web's.
  bool HasPage() const { return !ntp && !url.empty() && url != "about:blank"; }

  raw_ptr<content::Shell> shell = nullptr;
  std::string url;
  std::u16string title;
  SkBitmap thumbnail;
  bool ntp = false;       // the new tab page is there, over the page if it has one
  bool from_ntp = false;  // before its first page
  bool loading = false, can_go_back = false, can_go_forward = false;
  bool secure = false, bad_certificate = false;
  double progress = 0;
  base::TimeTicks last_shown;
  std::unique_ptr<TabObserver> observer;
  base::WeakPtrFactory<Tab> weak{this};
};

// What one reads in the address bar: no scheme, no "www.", no lone slash.
std::u16string DisplayUrl(const std::string& url);
bool LooksLikeAddress(const std::u16string& text);
GURL UrlForText(const std::u16string& text);
void CopyText(const std::string& text);

// What holds the pages (vs_platform_delegate.cc).
class PageHost {
 public:
  virtual ~PageHost() = default;
  // In front; null: none.
  virtual void ShowPage(content::Shell* shell) = 0;
  virtual void SetPageSize(const gfx::Size& size) = 0;
  // All that the field that has the focus holds from now on; its Enter; and that
  // nobody types into it any more.
  virtual void TypeInPage(const std::u16string& text) = 0;
  virtual void EnterInPage() = 0;
  virtual void LeaveField() = 0;
};

class AddressView;
class FindBar;
class InputBar;
class KeyRow;
class NewTabPage;
class Notice;
class VolumeBox;
class TabStack;
class Toolbar;

class Browser {
 public:
  static Browser& Get();

  // --- from the platform delegate ---
  void Start(PageHost* host);
  void SetWindowSize(const gfx::Size& size, float point_scale);
  void AddShell(content::Shell* shell);
  void RemoveShell(content::Shell* shell);
  void UpdateShell(content::Shell* shell);
  void FindReply(content::Shell* shell, int matches, int active);
  void SetFullscreen(content::Shell* shell, bool fullscreen);
  // How much of the toolbar the page's last frame leaves room for, 0 to 1.
  void ControlsShown(content::Shell* shell, float shown);
  void PageDragged(bool dragging);
  void PageFingerMoved() { finger_moved_ = true; }
  // A field of the page was touched, or has the focus no more; where its caret is.
  void EditInPage(const std::u16string& text, bool lines);
  void PageFieldGone();
  void CaretMoved(const gfx::Rect& caret);
  void SetVisible(bool visible);
  bool visible() const { return visible_; }
  void Exit();
  // The phone's own Back key. False: there was nothing to do.
  bool Back();
  // For trying things.
  void Do(const std::string& name);

  // --- from the tabs' observers ---
  void TabChanged(Tab* tab);
  void TabStartedNavigation(Tab* tab);
  void TabShowsNewPage(Tab* tab);
  void TabHasLoaded(Tab* tab);
  void TabIsDrawn(Tab* tab);

  // --- the interface's parts ---
  const std::vector<std::unique_ptr<Tab>>& tabs() const { return tabs_; }
  Tab* selected() const { return selected_; }
  void NewTab();
  void SelectTab(Tab* tab);
  void CloseTab(Tab* tab);
  void CloseAllTabs();
  void GoBack();
  void GoForward();
  bool CanGoForward() const;
  void ReloadOrStop();
  void GoHome();
  void NavigateToText(const std::u16string& text);
  void NavigateToUrl(const GURL& url);
  void OpenInNewTab(const GURL& url);
  void OpenInNewTabAndSelect(const std::string& url);
  void OpenRecentTab(const std::string& url);
  void ToggleBookmark();
  bool IsBookmarked() const;
  void ToggleDesktopSite();
  bool IsDesktopSite() const;
  void ToggleAdBlockForSite();
  bool IsAdBlockOn() const;
  void ApplyAdBlock();
  void Share();
  void ShowMenu();
  void ShowFindBar();
  void HideFindBar();
  void ShowTabs();
  void HideTabs();
  void ShowHistory();
  void ShowBookmarks();
  void ShowRecentTabs();
  void ShowSettings();
  void ShowClearData();
  void ShowAbout();
  void ShowLog();
  void ShowUpdate();
  void ShowDownloads();
  void ExitIfDone();
  void ShowNotice(const std::u16string& text);
  void ShowVolume(int volume);
  // A card with |commands| beside |at|. -> its number, for the two below (0: any).
  int ShowContextMenu(const gfx::Point& at, const std::u16string& title,
                       std::vector<std::pair<std::u16string, Action>> commands);
  void HideContextMenu(int number = 0);
  bool HasContextMenu(int number = 0) const;
  // What a page's list has (vs_select.cc): |chosen| hears which, or of none when it was
  // left as it is. By |at|, the list's own place.
  struct Choice {
    std::u16string title;
    bool heading = false, within = false, enabled = true, chosen = false, line = false;
  };
  int ShowChoices(const gfx::Rect& at, std::vector<Choice> choices, bool several,
                  std::function<void(std::optional<std::vector<int>>)> chosen);
  // Since the last touch.
  bool PageWasScrolled() const { return finger_moved_; }
  void ForgetSelection();
  void FetchIconsOf(const std::vector<std::string>& urls);

  void ApplyTheme();
  void ApplyLanguage();
  void ApplyToolbarSettings();
  void ApplySiteSettings();
  void ApplyPageZoom();
  void ClearData(bool history, bool site_data, bool cache);

  // The page's size on the screen, for the pictures of it.
  gfx::Size window_size() const { return size_; }
  bool editing() const { return editing_; }
  void CancelEditing();
  void Edit();
  content::BrowserContext* context() const;
  // Once nothing else lies over the browser and nobody types: one after another.
  void WhenFree(Action action);
  // What a tab was opened for was a file: it is as before, or gone.
  void PageWasFile(content::WebContents* contents);
  // Over all, until it goes by itself (lists, settings, questions).
  View* AddOverlay(std::unique_ptr<View> overlay);

 private:
  friend class base::NoDestructor<Browser>;
  friend class AddressView;
  friend class Toolbar;
  friend class FindBar;
  Browser();
  ~Browser();

  void Build();
  void Layout();
  void PlaceToolbar();
  void PlacePage();
  bool ToolbarSlides() const;
  void UpdateControlsHeights();
  void ShowToolbar();
  void LetToolbarSlide();
  void ToolbarFollowsPage();
  void SetPageBesideToolbar(bool beside);
  void RefreshChrome();
  bool RefreshTab(Tab* tab);
  bool CanGoBackIn(const Tab* tab) const;
  Tab* TabOf(content::Shell* shell);
  size_t IndexOf(const Tab* tab) const;
  void MakeShell(Tab* tab, const GURL& url);
  void ClosePage(Tab* tab);
  void ShowSelected();
  void DiscardIfNeeded();
  void TabsChanged();
  void RememberClosed(Tab* tab);
  void RestoreTabs();
  void SaveTabsNow();
  void SaveTabsSoon();
  void CopyPage(Tab* tab, int pixels, std::function<void(const SkBitmap&)> then);
  void CaptureThumbnail(Tab* tab);
  void KeepPicture(Tab* tab, bool always);
  bool HasTile(const std::string& url);
  void TryWaiting();
  void After(int ms, Tab* tab, std::function<void(Tab*)> what);
  Tab* InsertTab(std::unique_ptr<Tab> tab, size_t at);

  void BeginEditing();
  void EndEditing();
  void AddressTyped();
  void ShowSuggestions();
  void ConnectAhead(const GURL& url);
  void Find(bool forward, bool fresh);

  raw_ptr<PageHost> host_ = nullptr;
  gfx::Size size_;
  std::vector<std::unique_ptr<Tab>> tabs_;
  raw_ptr<Tab> selected_ = nullptr;
  raw_ptr<content::Shell> blank_ = nullptr;
  raw_ptr<Tab> adopting_ = nullptr;
  std::set<raw_ptr<content::Shell>> closing_;
  GURL pending_;  // asked for before the tabs were there
  bool restored_ = false, save_scheduled_ = false, visible_ = true, built_ = false;

  raw_ptr<NewTabPage> ntp_ = nullptr;
  raw_ptr<Button> shade_ = nullptr;
  raw_ptr<Table> suggestions_ = nullptr;
  raw_ptr<Toolbar> toolbar_ = nullptr;
  raw_ptr<FindBar> find_bar_ = nullptr;
  raw_ptr<KeyRow> keys_ = nullptr;
  raw_ptr<InputBar> input_ = nullptr;
  raw_ptr<Notice> notice_ = nullptr;
  raw_ptr<VolumeBox> volume_box_ = nullptr;
  raw_ptr<TabStack> stack_ = nullptr;
  base::OneShotTimer notice_timer_, waiting_timer_, volume_timer_;
  std::vector<Action> waiting_;
  Animation notice_fade_, volume_fade_;

  bool editing_ = false, typed_ = false, finding_ = false, fullscreen_ = false;
  bool put_away_ = false;
  gfx::Rect caret_;     // in the page
  int find_request_ = 0;
  std::set<std::string> connected_ahead_;

  // "Hide the toolbar when scrolling": how much of it shows, 0 to 1; what the
  // page last asked for (below 0: nothing); until when that is not taken.
  float toolbar_shown_ = 1, toolbar_asked_ = -1;
  base::TimeTicks toolbar_held_until_;
  bool page_dragging_ = false;
  bool finger_moved_ = false;
  int told_top_ = 0, told_bottom_ = 0;
};

// --- parts in files of their own --------------------------------------------------

// The menu (vs_menu.cc): a card that points to its button at |anchor|.
void OpenMenu(const gfx::Rect& anchor);
// A list or the settings over all (vs_lists.cc, vs_settings.cc).
void OpenHistory();
void OpenBookmarks();
void OpenRecentTabs();
void OpenSettings();
void OpenClearData();
void OpenAbout();
void OpenLog();

struct Answer {
  std::u16string word;
  Action action;
  bool strong = false;  // the one that is meant
};
// A question in the middle of the screen; |field|: with a line to type into, whose
// text the answer's action finds in it. |in_colors|: in the browser's own colors, as
// its toolbar and its menu, not as iOS 6 asked.
void Ask(const std::u16string& title, const std::u16string& text, std::vector<Answer> answers,
         std::shared_ptr<std::u16string> field = nullptr, bool in_colors = false);

// A page's row of a list: its site's icon, its title and its address.
void DrawPageRow(Painter& painter, const gfx::Rect& box, const std::string& url, const std::u16string& title, bool pressed,
                 SkColor ground, SkColor line);
// All of |pages|, or the history in sections, one a day; or one row saying that
// there is nothing.
struct Page;
void FillPageRows(Table* table, const std::vector<Page>& pages, bool days, const std::u16string& none, SkColor ground,
                  std::function<void(const std::string&)> tap, std::function<void(const std::string&)> erase);

// The new tab page (vs_new_tab_page.cc).
class NewTabPage : public View {
 public:
  virtual void Reload() = 0;
  virtual void GiveBack() = 0;
  virtual void ShowPanel(int panel) = 0;
};
std::unique_ptr<NewTabPage> MakeNewTabPage();

// The tabs as cards (vs_tab_stack.cc).
class TabStack : public View {
 public:
  virtual void Reload() = 0;
};
std::unique_ptr<TabStack> MakeTabStack();

}  // namespace venetium

#endif  // VENETIUM_SYMBIAN_SHELL_VS_BROWSER_H_
