// Copyright 2026 The Venetium-symbian Authors. GPL-3.0 (see LICENSE).

#include "venetium_symbian/shell/vs_browser.h"

#include <unistd.h>
#include <vs_host.h>

#include <algorithm>
#include <string_view>
#include <utility>

#include "base/command_line.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/i18n/case_conversion.h"
#include "base/logging.h"
#include "base/strings/escape.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "cc/input/browser_controls_offset_tag_modifications.h"
#include "cc/input/browser_controls_state.h"
#include "components/viz/common/frame_sinks/copy_output_result.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/browsing_data_remover.h"
#include "content/public/browser/host_zoom_map.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/reload_type.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_widget_host.h"
#include "content/public/browser/render_widget_host_view.h"
#include "content/public/browser/ssl_status.h"
#include "content/public/browser/storage_partition.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_observer.h"
#include "content/public/common/page_type.h"
#include "content/public/common/stop_find_action.h"
#include "content/shell/browser/shell.h"
#include "net/base/network_anonymization_key.h"
#include "net/base/registry_controlled_domains/registry_controlled_domain.h"
#include "net/base/schemeful_site.h"
#include "net/base/url_util.h"
#include "net/cert/cert_status_flags.h"
#include "services/network/public/mojom/cookie_manager.mojom.h"
#include "services/network/public/mojom/network_context.mojom.h"
#include "third_party/blink/public/common/input/web_input_event.h"
#include "third_party/blink/public/common/page/page_zoom.h"
#include "third_party/blink/public/common/renderer_preferences/renderer_preferences.h"
#include "third_party/blink/public/common/user_agent/user_agent_metadata.h"
#include "third_party/blink/public/common/web_preferences/web_preferences.h"
#include "third_party/blink/public/mojom/favicon/favicon_url.mojom.h"
#include "third_party/blink/public/mojom/frame/find_in_page.mojom.h"
#include "third_party/skia/include/core/SkCanvas.h"
#include "third_party/skia/include/core/SkPathBuilder.h"
#include "ui/base/page_transition_types.h"
#include "url/scheme_host_port.h"
#include "venetium_symbian/shell/vs_ad_block.h"
#include "venetium_symbian/shell/vs_app.h"
#include "venetium_symbian/shell/vs_error_page.h"
#include "venetium_symbian/shell/vs_identity.h"
#include "venetium_symbian/shell/vs_disks.h"
#include "venetium_symbian/shell/vs_downloads.h"
#include "venetium_symbian/shell/vs_film_pixels.h"
#include "venetium_symbian/shell/vs_look.h"
#include "venetium_symbian/shell/vs_site_icons.h"
#include "venetium_symbian/shell/vs_site_settings.h"
#include "venetium_symbian/shell/vs_store.h"
#include "venetium_symbian/shell/vs_strings.h"
#include "venetium_symbian/shell/vs_update.h"
#include "venetium_symbian/shell/vs_typed_address.h"

extern "C" long vs_syscall(long n, long a, long b, long c, long d, long e, long f);

namespace venetium {

namespace {

constexpr float kProgressHeight = 2.5f, kIconSize = 24, kButtonWidth = 41, kKeyRowHeight = 44, kSuggestionHeight = 52;

// How long after a page has loaded its site's icon is asked for, and its picture
// taken: when it is likely done with what it does at first; and after its first
// drawing: a heavy page loads for half a minute, and may be left before.
constexpr int kIconAfterLoad = 2500, kPictureAfterLoad = 6000, kPictureAfterDrawing = 10000;
constexpr size_t kTiles = 6;
constexpr int kTilePixels = 220, kThumbnailPixels = 240;
constexpr size_t kMostConnectedAhead = 3;
constexpr base::TimeDelta kToolbarHeld = base::Milliseconds(400);

// In the view in front that has such a row.
bool TapRow(View* view, const std::u16string& words) {
  const auto& children = view->children();
  for (auto it = children.rbegin(); it != children.rend(); ++it) {
    if (!(*it)->hidden() && ((*it)->TapRow(words) || TapRow(it->get(), words))) {
      return true;
    }
  }
  return false;
}

// Pages kept open at once, the one in front among them.
size_t MaxLiveTabs() {
  static const size_t most = [] {
    VsMemory memory = {};
    vs_syscall(VS_SYS_memory, reinterpret_cast<long>(&memory), 0, 0, 0, 0, 0);
    return (memory.total >> 20) <= 384 ? size_t{1} : size_t{2};
  }();
  return most;
}

// On its side a phone has room for Forward and Reload.
bool HasRoomForForward(int width) {
  return width >= P(460);
}

// A site of a URL, as the ad blocker's choice remembers it.
std::string SiteOf(const GURL& url) {
  return HostOf(url.spec());
}

// And as "Desktop site" does: the registrable domain, as Chrome.
std::string DomainOf(const GURL& url) {
  const std::string domain = net::registry_controlled_domains::GetDomainAndRegistry(
      url, net::registry_controlled_domains::INCLUDE_PRIVATE_REGISTRIES);
  return domain.empty() ? SiteOf(url) : domain;
}

// YouTube writes "app=desktop" into the address it sends a desktop's agent to,
// and gives its desktop page to whoever comes with that address, a phone too.
GURL PhonesAddress(const GURL& url) {
  std::string app;
  if (!url.DomainIs("youtube.com") || !net::GetValueForKeyInQuery(url, "app", &app) || app != "desktop") {
    return url;
  }
  return net::AppendOrReplaceQueryParameter(net::AppendOrReplaceQueryParameter(url, "app", std::nullopt), "persist_app",
                                            std::nullopt);
}

GURL AddressToLoad(const GURL& url) {
  return Store::Get().DesktopForSite(DomainOf(url)) ? url : PhonesAddress(url);
}

std::u16string Trimmed(const std::u16string& text) {
  return std::u16string(base::TrimWhitespace(text, base::TRIM_ALL));
}

// How well an icon a page names would do for its site's: one made for a home
// screen first, else the one nearest to what is wanted.
int WorthOf(const blink::mojom::FaviconURL& icon) {
  constexpr int kWanted = 64;
  const bool touch = icon.icon_type != blink::mojom::FaviconIconType::kFavicon;
  int size = 0;
  for (const gfx::Size& named : icon.icon_sizes) {
    if (!size || std::abs(named.width() - kWanted) < std::abs(size - kWanted)) {
      size = named.width();
    }
  }
  if (!size) {
    size = base::EndsWith(icon.icon_url.path(), ".svg") ? kWanted : touch ? 120 : icon.is_default_icon ? 16 : 32;
  }
  const int worth = size >= 48 ? 400 - std::min(300, std::abs(size - kWanted)) : size;
  return touch ? worth + 100 : worth;
}

}  // namespace

std::u16string DisplayUrl(const std::string& url) {
  std::string_view text = url;
  if (text == "about:blank") {
    return std::u16string();
  }
  for (std::string_view scheme : {"https://", "http://"}) {
    if (text.starts_with(scheme)) {
      text.remove_prefix(scheme.size());
      break;
    }
  }
  if (text.starts_with("www.")) {
    text.remove_prefix(4);
  }
  if (!text.empty() && text.find('/') == text.size() - 1) {
    text.remove_suffix(1);
  }
  // (A Russian Wikipedia's path in its letters, not %D0%97...)
  return base::UTF8ToUTF16(base::UnescapeURLComponent(
      text.substr(0, 600), base::UnescapeRule::SPACES | base::UnescapeRule::PATH_SEPARATORS |
                               base::UnescapeRule::URL_SPECIAL_CHARS_EXCEPT_PATH_SEPARATORS));
}

// Much as Chrome tells an address from words to search for. One with a scheme is
// one; else it is one word whose server has an ending that there is ("node.js" has
// none), or is four numbers, or one of the network at home.
bool LooksLikeAddress(const std::u16string& typed) {
  const std::string spec = base::UTF16ToUTF8(Trimmed(typed));
  if (spec.empty()) {
    return false;
  }
  const GURL url(spec);
  if (spec.find("://") != std::string::npos) {
    return url.is_valid() && (url.SchemeIsHTTPOrHTTPS() || url.SchemeIsFile());
  }
  if (spec.find_first_of(" \t\n") != std::string::npos) {
    return false;
  }
  if (url.is_valid() && (url.SchemeIs("about") || url.SchemeIs("data"))) {
    return true;
  }
  const std::string server = spec.substr(0, spec.find_first_of("/?#"));
  const GURL http("http://" + spec);
  if (!http.is_valid() || !http.has_host() || server.empty() || server.find('@') != std::string::npos) {
    return false;
  }
  if (http.HostIsIPAddress()) {
    // ("1.5" and "2026" can be written for one too.)
    return server[0] == '[' || std::ranges::count(server, '.') == 3;
  }
  if (http.has_port()) {
    return true;
  }
  const std::string_view host = http.host();
  if (host.find('.') == std::string_view::npos) {
    return host == "localhost" || spec.back() == '/';
  }
  for (std::string_view ending : {".local", ".lan", ".home", ".internal", ".localhost", ".test"}) {
    if (host.ends_with(ending)) {
      return true;
    }
  }
  return net::registry_controlled_domains::HostHasRegistryControlledDomain(
      host, net::registry_controlled_domains::EXCLUDE_UNKNOWN_REGISTRIES,
      net::registry_controlled_domains::INCLUDE_PRIVATE_REGISTRIES);
}

GURL UrlForText(const std::u16string& typed) {
  const std::u16string text = Trimmed(typed);
  if (LooksLikeAddress(text)) {
    const std::string spec = base::UTF16ToUTF8(text);
    const GURL url(spec);
    if (url.is_valid() && (spec.find("://") != std::string::npos || url.SchemeIs("about") || url.SchemeIs("data"))) {
      return url;
    }
    const GURL http("http://" + spec);
    if (http.is_valid()) {
      return HttpsFirst(http);
    }
  }
  return GURL(Store::Get().SearchUrl(text));
}

void CopyText(const std::string& text) {
  vs_syscall(VS_APP_copy, reinterpret_cast<long>(text.c_str()), text.size(), 0, 0, 0, 0);
}

// ---- where the engine asks (vs_site_settings.h) ------------------------------------------------------------

void OverrideWebPreferences(blink::web_pref::WebPreferences* prefs) {
  Store& store = Store::Get();
  prefs->javascript_enabled = store.javascript();
  prefs->images_enabled = store.images();
  prefs->loads_images_automatically = store.images();
}

bool CanCreateWindow(bool user_gesture) {
  if (user_gesture || !Store::Get().block_popups()) {
    return true;
  }
  LOG(WARNING) << "vs: a pop-up without a tap blocked";
  Browser::Get().ShowNotice(L("Pop-up blocked"));
  return false;
}

// ---- a tab's page ---------------------------------------------------------------------------------------------

class TabObserver : public content::WebContentsObserver {
 public:
  TabObserver(content::WebContents* contents, Tab* tab) : content::WebContentsObserver(contents), tab_(tab) {}

  void LoadProgressChanged(double progress) override {
    if (progress - tab_->progress > 0.02 || progress < tab_->progress || progress >= 1) {
      tab_->progress = progress;
      Changed();
    }
  }

  void DidStartNavigation(content::NavigationHandle* handle) override {
    if (!handle->IsInPrimaryMainFrame() || handle->IsSameDocument()) {
      return;
    }
    asked_ = handle->NavigationStart();
    answered_ = base::TimeTicks();
    handle->SetIsOverridingUserAgent(Store::Get().DesktopForSite(DomainOf(handle->GetURL())));
    Browser::Get().TabStartedNavigation(tab_);
  }

  void ReadyToCommitNavigation(content::NavigationHandle* handle) override {
    if (handle->IsInPrimaryMainFrame() && !handle->IsSameDocument()) {
      answered_ = base::TimeTicks::Now();
    }
  }

  void DidFinishNavigation(content::NavigationHandle* handle) override {
    if (!handle->IsInPrimaryMainFrame()) {
      return;
    }
    if (handle->HasCommitted() && !handle->IsSameDocument()) {
      if (!answered_.is_null()) {
        LOG(WARNING) << "vs: " << handle->GetURL().host() << ": answered after " << (answered_ - asked_).InMilliseconds()
                     << " ms, begun " << (base::TimeTicks::Now() - answered_).InMilliseconds() << " ms later";
        loading_ = asked_;
      }
      icons_.clear();
      ++page_;
      Browser::Get().TabShowsNewPage(tab_);
    }
    if (handle->HasCommitted() && !handle->IsErrorPage() && handle->GetURL().SchemeIsHTTPOrHTTPS()) {
      Store::Get().AddVisit(handle->GetURL().spec(), web_contents()->GetTitle());
    }
    Changed();
  }

  void TitleWasSet(content::NavigationEntry* entry) override {
    if (entry && entry == web_contents()->GetController().GetLastCommittedEntry()) {
      Store::Get().SetTitle(entry->GetURL().spec(), entry->GetTitle());
    }
    Changed();
  }

  void DidChangeVisibleSecurityState() override { Changed(); }

  void DidUpdateFaviconURL(content::RenderFrameHost* frame,
                           const std::vector<blink::mojom::FaviconURLPtr>& candidates) override {
    if (!frame->IsInPrimaryMainFrame()) {
      return;
    }
    std::vector<std::pair<int, GURL>> icons;
    for (const auto& icon : candidates) {
      if (icon->icon_url.SchemeIsHTTPOrHTTPS() || icon->icon_url.SchemeIs("data")) {
        icons.emplace_back(WorthOf(*icon), icon->icon_url);
      }
    }
    std::ranges::stable_sort(icons, [](const auto& a, const auto& b) { return a.first > b.first; });
    icons_.clear();
    for (const auto& [worth, url] : icons) {
      icons_.push_back(url);
    }
  }

  // An error page's buttons (vs_error_page.h): only an error page of the tab's
  // main frame is listened to, and a certificate's exception is only ever for the
  // address that page failed to load.
  void OnDidAddMessageToConsole(content::RenderFrameHost* frame, blink::mojom::ConsoleMessageLevel level,
                                const std::u16string& message, int32_t line, const std::u16string& source,
                                const std::optional<std::u16string>& stack) override {
    if (!frame->IsErrorDocument() || !frame->IsInPrimaryMainFrame()) {
      return;
    }
    const std::string text = base::UTF16ToUTF8(message);
    if (!text.starts_with(kErrorPageMessagePrefix)) {
      return;
    }
    const std::string what = text.substr(std::string_view(kErrorPageMessagePrefix).size());
    const GURL url = frame->GetLastCommittedURL();
    if ((what == "cert-proceed" || what == "cert-always") && url.SchemeIs(url::kHttpsScheme)) {
      AllowCertificateErrorsFor(url, what == "cert-always");
      web_contents()->GetController().Reload(content::ReloadType::NORMAL, false);
    } else if (what == "back") {
      Later(0, [tab = tab_->weak.GetWeakPtr()] {
        // (Back to the page before, else to the new tab page.)
        Browser& browser = Browser::Get();
        if (tab && browser.selected() == tab.get()) {
          tab->can_go_back ? browser.GoBack() : browser.GoHome();
        }
      });
    }
  }

  void DidStartLoading() override { Changed(); }
  void DidStopLoading() override {
    if (!loading_.is_null()) {
      LOG(WARNING) << "vs: the page has loaded " << (base::TimeTicks::Now() - loading_).InMilliseconds()
                   << " ms after it was asked for";
      loading_ = base::TimeTicks();
    }
    Changed();
    Browser::Get().TabHasLoaded(tab_);
  }
  void DidFirstVisuallyNonEmptyPaint() override {
    if (!loading_.is_null()) {
      LOG(WARNING) << "vs: the page is first drawn " << (base::TimeTicks::Now() - loading_).InMilliseconds()
                   << " ms after it was asked for";
    }
    Browser::Get().TabIsDrawn(tab_);
  }

  // The page's icons, the best first.
  const std::vector<GURL>& icons() const { return icons_; }
  // Another number for each page that is loaded.
  int page() const { return page_; }

 private:
  void Changed() { Browser::Get().TabChanged(tab_); }

  raw_ptr<Tab> tab_;
  base::TimeTicks asked_, answered_, loading_;
  std::vector<GURL> icons_;
  int page_ = 0;
};

Tab::Tab() = default;
Tab::~Tab() = default;

std::u16string Tab::Name() const {
  if (!HasPage()) {
    return L("New tab");
  }
  return title.empty() ? DisplayUrl(url) : title;
}

// ---- the toolbar ----------------------------------------------------------------------------------------------------

namespace {

// Of a bar: an icon, lit from below.
class BarButton : public Button {
 public:
  explicit BarButton(Icon icon) : icon_(icon) {}
  void SetIcon(Icon icon) {
    if (icon != icon_) {
      icon_ = icon;
      Redraw();
    }
  }
  void Draw(Painter& painter) override {
    const Palette& c = Colors();
    if (pressed()) {
      gfx::Rect box = bounds();
      box.Inset(gfx::Insets::VH((height() - P(36)) / 2, P(2)));
      DrawPressed(painter, box);
    }
    DrawIcon(painter, icon_, kIconSize, enabled() ? c.icon : c.disabled_icon, bounds(), c.icon_light);
  }

 private:
  Icon icon_;
};

class TabsButton : public Button {
 public:
  void SetCount(int count) {
    if (count != count_) {
      count_ = count;
      Redraw();
    }
  }
  void Draw(Painter& painter) override {
    const Palette& c = Colors();
    if (pressed()) {
      gfx::Rect box = bounds();
      box.Inset(gfx::Insets::VH((height() - P(36)) / 2, P(2)));
      DrawPressed(painter, box);
    }
    DrawTabCount(painter, count_, c.icon, bounds(), c.icon_light);
  }

 private:
  int count_ = 0;
};

class WordButton : public Button {
 public:
  void Draw(Painter& painter) override {
    const Palette& c = Colors();
    painter.Text(L("Cancel"), {14, true}, pressed() ? c.field_icon : c.dark ? c.text : Rgb(0x555555), bounds(),
                 Align::kCenter);
  }
};

// The cross that empties a field.
class ClearButton : public Button {
 public:
  void Draw(Painter& painter) override {
    const float r = 9 * PointScale();
    const gfx::RectF ring(width() / 2.f - r, height() / 2.f - r, 2 * r, 2 * r);
    painter.Round(ring, r, pressed() ? Rgb(0x808080) : Rgb(0xb4b4b4));
    DrawIcon(painter, Icon::kClose, 11, Colors().field, bounds());
  }
};

}  // namespace

// The address as one reads it: its server dark, the rest paler, with a lock if the
// page came over a connection that is safe. For a page of the search engine's what
// was searched for.
class AddressView : public View {
 public:
  AddressView() {
    field_ = Make<Field>(Font{15}, Colors().text, Colors().field);
    field_->address = true;
    field_->SetHidden(true);
    clear_ = Make<ClearButton>();
    clear_->SetHidden(true);
    clear_->on_tap = [this] {
      field_->SetText(std::u16string());
      field_->on_change();
    };
  }
  Field* field() { return field_; }

  void Show(Tab* tab, bool editing) {
    editing_ = editing;
    const Palette& c = Colors();
    const bool page = tab && tab->HasPage();
    const std::optional<std::u16string> query =
        page && tab->secure ? Store::Get().SearchQueryOf(tab->url) : std::nullopt;
    std::u16string text = query ? *query : page ? DisplayUrl(tab->url) : std::u16string();
    Icon icon = Icon::kSearch;
    SkColor color = c.field_icon;
    if (page && !query && !editing) {
      icon = tab->secure ? Icon::kLock : tab->bad_certificate ? Icon::kInfo : Icon::kGlobe;
      color = tab->secure ? c.lock : tab->bad_certificate ? Rgb(0xc5362b) : c.field_icon;
    }
    size_t path = query ? std::u16string::npos : text.find(u'/');
    path = path == std::u16string::npos ? text.size() : path;
    if (text != text_ || icon != icon_ || color != color_ || path != path_) {
      text_ = text;
      icon_ = icon;
      color_ = color;
      path_ = path;
      Redraw();
    }
    field_->SetHidden(!editing);
    clear_->SetHidden(!editing || field_->text.empty());
  }
  void ApplyTheme() {
    field_->SetColors(Colors().text, Colors().field);
    field_->placeholder_color = Colors().placeholder;
    field_->placeholder = L("Search or type web address");
    Redraw();
  }
  void TextChanged() { clear_->SetHidden(!editing_ || field_->text.empty()); }

  void Layout() override {
    const int text = P(30), clear = P(30);
    field_->SetFrame(gfx::Rect(text, 3, std::max(0, width() - text - clear), height() - 7));
    clear_->SetFrame(gfx::Rect(width() - clear, 0, clear, height()));
  }
  void Draw(Painter& painter) override {
    const Palette& c = Colors();
    DrawField(painter, bounds());
    DrawIcon(painter, icon_, 16, color_, gfx::Rect(P(8), 0, P(16), height()));
    if (editing_) {
      return;
    }
    const gfx::Rect box(P(30), 0, width() - P(30) - P(5), height());
    if (text_.empty()) {
      painter.Text(L("Search or type web address"), {15}, c.placeholder, box);
    } else {
      painter.Marked(text_, {15}, c.text, path_, text_.size(), {15}, c.secondary_text, box);
    }
  }
  bool TouchDown(const gfx::Point& at) override { return true; }
  void TouchUp(const gfx::Point& at) override {
    if (!editing_ && bounds().Contains(at)) {
      Browser::Get().Edit();
    }
  }

 private:
  raw_ptr<Field> field_;
  raw_ptr<Button> clear_;
  std::u16string text_;
  size_t path_ = 0;
  Icon icon_ = Icon::kSearch;
  SkColor color_ = 0;
  bool editing_ = false;
};

class Toolbar : public View {
 public:
  Toolbar() {
    set_opaque(true);
    Browser& browser = Browser::Get();
    back = Make<BarButton>(Icon::kBack);
    back->on_tap = [&browser] { browser.GoBack(); };
    forward = Make<BarButton>(Icon::kForward);
    forward->on_tap = [&browser] { browser.GoForward(); };
    reload = Make<BarButton>(Icon::kReload);
    reload->on_tap = [&browser] { browser.ReloadOrStop(); };
    address = Make<AddressView>();
    menu = Make<BarButton>(Icon::kMenu);
    menu->on_tap = [&browser] { browser.ShowMenu(); };
    tabs = Make<TabsButton>();
    tabs->on_tap = [&browser] { browser.ShowTabs(); };
    cancel = Make<WordButton>();
    cancel->on_tap = [&browser] { browser.CancelEditing(); };
  }

  // The buttons of a phone's, and the address between them; it takes the whole bar
  // while one types it.
  void Layout() override {
    const bool alone = editing_;
    const bool room = HasRoomForForward(width());
    back->SetHidden(alone);
    forward->SetHidden(alone || !room);
    reload->SetHidden(alone || !room);
    menu->SetHidden(alone);
    tabs->SetHidden(alone);
    cancel->SetHidden(!alone);
    const int button = P(kButtonWidth), h = height();
    int x = P(2), end = width() - P(2);
    for (Button* one : {static_cast<Button*>(back), static_cast<Button*>(forward), static_cast<Button*>(reload)}) {
      if (!one->hidden()) {
        one->SetFrame(gfx::Rect(x, 0, button, h));
        x += button;
      }
    }
    if (alone) {
      const int own = TextWidth(L("Cancel"), {14, true}) + P(14);
      end -= own;
      cancel->SetFrame(gfx::Rect(end, 0, own, h));
      x = P(7);
    } else {
      tabs->SetFrame(gfx::Rect(end - button, 0, button, h));
      menu->SetFrame(gfx::Rect(end - 2 * button, 0, button, h));
      end -= 2 * button + P(2);
      x += P(1);
    }
    address->SetFrame(gfx::Rect(x, (h - P(kFieldHeight)) / 2, std::max(0, end - x), P(kFieldHeight)));
  }

  void SetEditing(bool editing) {
    if (editing != editing_) {
      editing_ = editing;
      Layout();
      Redraw();
    }
  }
  void SetAtBottom(bool at_bottom) {
    if (at_bottom != at_bottom_) {
      at_bottom_ = at_bottom;
      Redraw();
    }
  }
  // Below 0: none.
  void SetProgress(double progress) {
    const int now = progress < 0 ? 0 : static_cast<int>(width() * std::clamp(progress, 0.05, 1.0));
    if (now != progress_) {
      const int from = std::min(now, progress_), to = std::max(now, progress_);
      progress_ = now;
      Redraw(gfx::Rect(from, at_bottom_ ? 0 : height() - P(kProgressHeight), to - from, P(kProgressHeight)));
    }
  }

  void Draw(Painter& painter) override {
    DrawToolbar(painter, bounds(), at_bottom_);
    if (progress_ > 0) {
      const int h = P(kProgressHeight);
      painter.Fill(gfx::Rect(0, at_bottom_ ? 0 : height() - h, progress_, h), Colors().accent);
    }
  }
  // (Nothing behind the bar is meant.)
  bool TouchDown(const gfx::Point& at) override { return true; }

  raw_ptr<BarButton> back, forward, reload, menu;
  raw_ptr<TabsButton> tabs;
  raw_ptr<WordButton> cancel;
  raw_ptr<AddressView> address;

 private:
  bool editing_ = false, at_bottom_ = false;
  int progress_ = 0;
};

// Over the toolbar: words to find in the page, which of them, up, down, away.
class FindBar : public View {
 public:
  FindBar() {
    set_opaque(true);
    text = Make<Field>(Font{16}, Colors().text, Colors().field);
    text->address = true;
    up_ = Make<BarButton>(Icon::kUp);
    up_->on_tap = [] { Browser::Get().Find(false, false); };
    down_ = Make<BarButton>(Icon::kDown);
    down_->on_tap = [] { Browser::Get().Find(true, false); };
    close_ = Make<BarButton>(Icon::kClose);
    close_->on_tap = [] { Browser::Get().HideFindBar(); };
    text->on_change = [] { Browser::Get().Find(true, true); };
    text->on_enter = [] { Browser::Get().Find(true, false); };
  }
  void SetCount(const std::u16string& count) {
    if (count != count_) {
      count_ = count;
      Layout();
      Redraw();
    }
  }
  void ApplyTheme() {
    text->SetColors(Colors().text, Colors().field);
    text->placeholder = L("Find in page");
    text->placeholder_color = Colors().placeholder;
    Redraw();
  }
  void Layout() override {
    int end = width() - P(2);
    for (Button* button : {static_cast<Button*>(close_), static_cast<Button*>(down_), static_cast<Button*>(up_)}) {
      end -= P(kButtonWidth);
      button->SetFrame(gfx::Rect(end, 0, P(kButtonWidth), height()));
    }
    box_ = gfx::Rect(P(7), (height() - P(kFieldHeight)) / 2, std::max(0, end - P(10)), P(kFieldHeight));
    const int count = count_.empty() ? P(8) : TextWidth(count_, {14}) + P(16);
    text->SetFrame(gfx::Rect(box_.x() + P(9), box_.y() + 3, std::max(0, box_.width() - P(9) - count), box_.height() - 7));
  }
  void Draw(Painter& painter) override {
    DrawToolbar(painter, bounds(), Store::Get().toolbar_at_bottom());
    DrawField(painter, box_);
    gfx::Rect count = box_;
    count.Inset(gfx::Insets::TLBR(0, 0, 0, P(8)));
    painter.Text(count_, {14}, Colors().secondary_text, count, Align::kRight);
  }
  bool TouchDown(const gfx::Point& at) override { return true; }

  raw_ptr<Field> text;

 private:
  raw_ptr<BarButton> up_, down_, close_;
  std::u16string count_;
  gfx::Rect box_;
};

// Over the keyboard as an address is typed: what addresses are made of and a
// keyboard has not at hand.
class KeyRow : public View {
 public:
  explicit KeyRow(std::function<void(const std::u16string&)> typed) : typed_(std::move(typed)) { set_opaque(true); }

  void Fill() {
    RemoveAll();
    keys_.clear();
    std::vector<std::u16string> texts = {u":", u".", u"-", u"/"};
    // The ending of the addresses of whoever reads the interface's language.
    static constexpr struct {
      const char* language;
      const char16_t* ending;
    } kEndings[] = {{"be", u".by"}, {"bg", u".bg"}, {"cs", u".cz"}, {"de", u".de"}, {"el", u".gr"}, {"es", u".es"},
                    {"fa", u".ir"}, {"fr", u".fr"}, {"he", u".il"}, {"hi", u".in"}, {"hu", u".hu"}, {"id", u".id"},
                    {"it", u".it"}, {"ja", u".jp"}, {"kk", u".kz"}, {"ko", u".kr"}, {"nl", u".nl"}, {"pl", u".pl"},
                    {"pt", u".br"}, {"ro", u".ro"}, {"ru", u".ru"}, {"th", u".th"}, {"tr", u".tr"}, {"uk", u".ua"},
                    {"uz", u".uz"}, {"vi", u".vn"}, {"zh-Hans", u".cn"}, {"zh-Hant", u".tw"}};
    const std::string language = CurrentLanguage();
    for (const auto& [code, ending] : kEndings) {
      if (language == code) {
        texts.push_back(ending);
      }
    }
    texts.push_back(u".com");
    for (const std::u16string& text : texts) {
      Key* key = Make<Key>(text);
      key->on_tap = [this, text] { typed_(text); };
      keys_.push_back(key);
    }
    Layout();
  }
  void Layout() override {
    if (keys_.empty()) {
      return;
    }
    const int gap = P(9), count = static_cast<int>(keys_.size()), h = P(36);
    const int w = std::min(P(44), (width() - gap * (count + 1)) / count);
    int x = (width() - count * w - (count - 1) * gap) / 2;
    for (Key* key : keys_) {
      key->SetFrame(gfx::Rect(x, (height() - h) / 2, w, h));
      x += w + gap;
    }
  }
  void Draw(Painter& painter) override {
    painter.Fill(bounds(), Rgb(0x121212));
    painter.Fill(gfx::Rect(width(), 1), SK_ColorBLACK);
  }
  bool TouchDown(const gfx::Point& at) override { return true; }

 private:
  class Key : public Button {
   public:
    explicit Key(const std::u16string& text) : text_(text) {}
    void Draw(Painter& painter) override {
      const float r = 5 * PointScale();
      const int foot = 2;
      painter.Round(gfx::RectF(0, foot, width(), height() - foot), r, SK_ColorBLACK);
      const gfx::Rect face(width(), height() - foot);
      Painter::Clip clip(painter, gfx::RectF(face), r);
      painter.Gradient(face, Rgb(pressed() ? 0xc4c5ca : 0xfafafb), Rgb(pressed() ? 0xb3b4ba : 0xdbdbe0));
      painter.Text(text_, Fitting(text_, {16, true}, face.width() - 2, 11), SK_ColorBLACK, face, Align::kCenter);
    }

   private:
    const std::u16string text_;
  };
  std::vector<raw_ptr<Key>> keys_;
  std::function<void(const std::u16string&)> typed_;
};

// Over the keyboard while one types into a page's field: the phone's editor is no
// part of a page. What is typed is in the page at once.
class InputBar : public View {
 public:
  InputBar() {
    set_opaque(true);
    text = Make<Field>(Font{16}, Colors().text, Colors().field);
    done = Make<DoneButton>();
  }
  int WantedHeight() const { return P(text->lines ? 78 : kToolbarHeight); }
  void ApplyTheme() {
    text->SetColors(Colors().text, Colors().field);
    Redraw();
  }
  void Layout() override {
    const int own = TextWidth(L("Done"), {14, true}) + P(18);
    done->SetFrame(gfx::Rect(width() - own, 0, own, height()));
    box_ = gfx::Rect(P(7), P(7), std::max(0, width() - own - P(7)), height() - P(14));
    text->SetFrame(gfx::Rect(box_.x() + P(8), box_.y() + 3, std::max(0, box_.width() - P(14)), box_.height() - 7));
  }
  void Draw(Painter& painter) override {
    DrawToolbar(painter, bounds(), true);
    DrawField(painter, box_);
  }
  bool TouchDown(const gfx::Point& at) override { return true; }

  raw_ptr<Field> text;
  raw_ptr<Button> done;

 private:
  class DoneButton : public Button {
   public:
    void Draw(Painter& painter) override {
      const Palette& c = Colors();
      painter.Text(L("Done"), {14, true}, pressed() ? c.field_icon : c.dark ? c.text : Rgb(0x555555), bounds(),
                   Align::kCenter);
    }
  };
  gfx::Rect box_;
};

// A few words at the foot, for a moment.
class Notice : public View {
 public:
  void SetText(const std::u16string& text) {
    text_ = text;
    Redraw();
  }
  int HeightFor(int width) const { return TextHeight(text_, {15}, width - 2 * P(16)) + 2 * P(12); }
  void Draw(Painter& painter) override {
    painter.Round(gfx::RectF(bounds()), 6 * PointScale(), Colors().dark ? 0xf5383838 : 0xf0333333);
    gfx::Rect box = bounds();
    box.Inset(gfx::Insets::VH(P(12), P(16)));
    painter.Lines(text_, {15}, SK_ColorWHITE, box);
  }
  bool Contains(const gfx::Point& at) const override { return false; }

 private:
  std::u16string text_;
};

// How loud it is, as iOS 6 showed it: a dark see-through square in the middle, a speaker,
// and sixteen steps.
class VolumeBox : public View {
 public:
  static constexpr int kSteps = 16;
  void SetVolume(int volume) {
    volume_ = std::clamp(volume, 0, kSteps);
    Redraw();
  }
  void Draw(Painter& painter) override {
    const float p = PointScale();
    painter.Round(gfx::RectF(bounds()), 10 * p, 0xa6000000);
    painter.Text(L("Volume"), {17, true}, SK_ColorWHITE, gfx::Rect(P(8), P(10), width() - 2 * P(8), P(24)), Align::kCenter);
    // The speaker; what comes out of it, unless it is silent.
    SkCanvas* canvas = painter.canvas();
    canvas->save();
    canvas->translate((width() - 78 * p) / 2, 42 * p);
    canvas->scale(p, p);
    SkPathBuilder speaker;
    speaker.moveTo(2, 25);
    speaker.lineTo(15, 25);
    speaker.lineTo(35, 7);
    speaker.lineTo(35, 67);
    speaker.lineTo(15, 49);
    speaker.lineTo(2, 49);
    speaker.close();
    const SkPath body = speaker.detach();
    painter.Path(body, SK_ColorWHITE);
    painter.Stroke(body, SK_ColorWHITE, 3);
    if (volume_ > 0) {
      for (float radius : {13.f, 25.f, 37.f}) {
        SkPathBuilder wave;
        wave.addArc(SkRect::MakeLTRB(38 - radius, 37 - radius, 38 + radius, 37 + radius), -42, 84);
        painter.Stroke(wave.detach(), SK_ColorWHITE, 5.5f);
      }
    } else {
      SkPathBuilder cross;
      cross.moveTo(48, 27);
      cross.lineTo(68, 47);
      cross.moveTo(68, 27);
      cross.lineTo(48, 47);
      painter.Stroke(cross.detach(), SK_ColorWHITE, 5.5f);
    }
    canvas->restore();
    // (Whole pixels: else some steps are wider than others.)
    const int wide = P(7), gap = std::max(P(1), 1), high = P(6), all = kSteps * wide + (kSteps - 1) * gap;
    const int left = (width() - all) / 2, top = height() - P(16) - high;
    painter.Fill(gfx::Rect(left - gap, top - gap, all + 2 * gap, high + 2 * gap), 0x80000000);
    for (int i = 0; i < volume_; ++i) {
      painter.Fill(gfx::Rect(left + i * (wide + gap), top, wide, high), SK_ColorWHITE);
    }
  }
  bool Contains(const gfx::Point& at) const override { return false; }

 private:
  int volume_ = 0;
};

namespace {

class Shade : public Button {
 public:
  void Draw(Painter& painter) override { painter.Fill(bounds(), 0x80000000); }
  bool TouchDown(const gfx::Point& at) override {
    Later(0, [] { Browser::Get().CancelEditing(); });
    return true;
  }
};

}  // namespace

// ---- the browser ---------------------------------------------------------------------------------------------------------

// static
Browser& Browser::Get() {
  static base::NoDestructor<Browser> browser;
  return *browser;
}

Browser::Browser() = default;
Browser::~Browser() = default;

void Browser::Start(PageHost* host) {
  LOG(WARNING) << "vs: the browser begins";
  host_ = host;
  if (base::CommandLine::ForCurrentProcess()->HasSwitch("vs-film-planes")) {
    g_film_planes = true;  // (On a PC, which has no such chip: for trying it.)
  }
  SetDark(Store::Get().dark_theme());
  ApplyAdBlock();
  UpdateControlsHeights();
}

void Browser::SetWindowSize(const gfx::Size& size, float point_scale) {
  if (size.IsEmpty()) {
    return;
  }
  if (point_scale > 0) {
    SetPointScale(point_scale);
  }
  size_ = size;
  Root::Get().SetSize(size);
  const bool first = !built_;
  if (first) {
    Build();
  }
  Layout();
  if (first) {
    ShowSelected();  // (The tabs may have been there before the screen's size.)
  }
}

void Browser::Build() {
  built_ = true;
  View* window = Root::Get().window();
  ntp_ = window->Add(MakeNewTabPage());
  ntp_->SetHidden(true);
  shade_ = window->Make<Shade>();
  shade_->SetHidden(true);
  suggestions_ = window->Make<Table>();
  suggestions_->set_opaque(true);
  suggestions_->SetHidden(true);
  suggestions_->on_scroll = [this] {
    // The keyboard makes room for them, and what is typed stays.
    if (editing_ && Root::Get().HasTouch() && toolbar_->address->field()->editing()) {
      put_away_ = true;
      toolbar_->address->field()->End();
      put_away_ = false;
    }
  };
  toolbar_ = window->Make<Toolbar>();
  Field* address = toolbar_->address->field();
  address->on_change = [this] {
    toolbar_->address->TextChanged();
    AddressTyped();
  };
  address->on_enter = [this] {
    const std::u16string text = Trimmed(toolbar_->address->field()->text);
    if (!text.empty()) {
      CancelEditing();
      NavigateToText(text);
    }
  };
  address->on_end = [this] {
    if (!put_away_) {
      EndEditing();
    }
  };
  find_bar_ = window->Make<FindBar>();
  find_bar_->SetHidden(true);
  keys_ = window->Make<KeyRow>([this](const std::u16string& text) { toolbar_->address->field()->TypeMore(text); });
  keys_->SetHidden(true);
  input_ = window->Make<InputBar>();
  input_->SetHidden(true);
  input_->text->on_change = [this] { host_->TypeInPage(input_->text->text); };
  input_->text->on_enter = [this] { host_->EnterInPage(); };
  input_->text->on_end = [this] {
    host_->LeaveField();
    PageFieldGone();
  };
  input_->done->on_tap = [this] {
    host_->LeaveField();
    PageFieldGone();
  };
  notice_ = window->Make<Notice>();
  notice_->SetHidden(true);
  volume_box_ = window->Make<VolumeBox>();
  volume_box_->SetHidden(true);
  Root::Get().on_keyboard = [this] { Layout(); };
  SiteIcons::Get().on_change = [this] {
    if (ntp_ && !ntp_->hidden()) {
      ntp_->Reload();
    }
    if (editing_) {
      suggestions_->Reload();
    }
    if (stack_) {
      stack_->Redraw();
    }
  };
  ApplyTheme();
}

void Browser::ApplyTheme() {
  SetDark(Store::Get().dark_theme());
  SetEraseWord(L("Delete"));
  Root::Get().ground = Colors().page;
  if (!built_) {
    return;
  }
  toolbar_->address->ApplyTheme();
  find_bar_->ApplyTheme();
  input_->ApplyTheme();
  keys_->Fill();
  suggestions_->set_background(Colors().menu);
  ntp_->Reload();
  RefreshChrome();
  Layout();
  Root::Get().Invalidate(gfx::Rect(size_));
}

// ---- where everything is -----------------------------------------------------------------------------------------------------

// Whether the toolbar goes as a page scrolls, and comes back.
bool Browser::ToolbarSlides() const {
  return !fullscreen_ && Store::Get().hide_toolbar_on_scroll();
}

// The pages' compositors slide such a toolbar, so they are told of it.
void Browser::UpdateControlsHeights() {
  const int height = ToolbarSlides() ? P(kToolbarHeight) : 0;
  const bool bottom = Store::Get().toolbar_at_bottom();
  const int top = bottom ? 0 : height, foot = bottom ? height : 0;
  if (top != told_top_ || foot != told_bottom_) {
    told_top_ = top;
    told_bottom_ = foot;
    content::Shell::SetControlsHeights(top, foot);
  }
}

// The toolbar at the top, or at the bottom, where it rises over the keyboard while
// one types in it; none in fullscreen. The page takes the room left. If the toolbar
// slides, the page keeps the size it has without one.
void Browser::Layout() {
  if (!built_) {
    return;
  }
  const int w = size_.width(), h = size_.height(), bar = P(kToolbarHeight);
  const bool bottom = Store::Get().toolbar_at_bottom();
  UpdateControlsHeights();
  if (!ToolbarSlides()) {
    toolbar_shown_ = 1;
  }
  const bool keys = editing_ && Root::Get().keyboard() > 0;
  const int keyboard = Root::Get().keyboard() + (keys ? P(kKeyRowHeight) : 0);
  keys_->SetFrame(gfx::Rect(0, h - keyboard, w, P(kKeyRowHeight)));
  keys_->SetHidden(!keys);
  if (!input_->hidden()) {
    const int height = input_->WantedHeight();
    input_->SetFrame(gfx::Rect(0, h - keyboard - height, w, height));
  }
  toolbar_->SetHidden(fullscreen_);
  toolbar_->SetAtBottom(bottom);
  toolbar_->SetFrame(gfx::Rect(0, bottom ? h - bar - (editing_ ? keyboard : 0) : 0, w, bar));
  find_bar_->SetFrame(gfx::Rect(0, bottom ? h - Root::Get().keyboard() - bar : 0, w, bar));
  const int top = bottom || fullscreen_ ? 0 : bar;
  const int room = fullscreen_ ? h : h - bar;
  ntp_->SetFrame(gfx::Rect(0, top, w, std::max(0, room)));
  shade_->SetFrame(gfx::Rect(0, top, w, h - top));
  suggestions_->SetFrame(gfx::Rect(0, bottom ? 0 : bar, w, std::max(0, h - keyboard - bar)));
  if (host_) {
    host_->SetPageSize(gfx::Size(w, ToolbarSlides() ? h : room));
  }
  PlaceToolbar();
  std::vector<View*> over;
  for (const auto& view : Root::Get().window()->children()) {
    if (view->AsOverlay() || view.get() == stack_) {
      over.push_back(view.get());
    }
  }
  for (View* view : over) {
    view->SetFrame(gfx::Rect(size_));
    view->LayoutNow();
  }
  if (!notice_->hidden()) {
    const int width = std::min(w - P(24), P(480)), height = notice_->HeightFor(width);
    const int foot = h - std::max(keyboard, bottom && !fullscreen_ ? bar : 0);
    notice_->SetFrame(gfx::Rect((w - width) / 2, foot - P(16) - height, width, height));
  }
  if (!volume_box_->hidden()) {
    volume_box_->SetFrame(gfx::Rect((w - P(155)) / 2, (h - P(155)) / 2, P(155), P(155)));
  }
}

// The toolbar where the page's scroll has it, and the page with it: only moved.
void Browser::PlaceToolbar() {
  const int away = lround(P(kToolbarHeight) * (1 - toolbar_shown_));
  const bool bottom = Store::Get().toolbar_at_bottom();
  toolbar_->SetSlide(editing_ || finding_ ? 0 : bottom ? away : -away);
  PlacePage();
}

void Browser::PlacePage() {
  const Tab* tab = selected_;
  if (!tab || tab->ntp || !tab->shell) {
    Root::Get().SetPage(gfx::Rect());
    return;
  }
  const int bar = P(kToolbarHeight), away = lround(bar * (1 - toolbar_shown_));
  const bool bottom = Store::Get().toolbar_at_bottom();
  int top = fullscreen_ || bottom ? 0 : bar - away;
  if (!input_->hidden()) {
    // (So much higher that what is typed is seen over the bar and the keyboard. The
    // page itself keeps its size: to lay it out twice takes a heavy one seconds.)
    const int foot = input_->frame().y() - P(10), caret = top + caret_.bottom();
    if (caret_.height() > 0 && caret > foot) {
      top -= std::min(caret - foot, top + caret_.y());
    }
  }
  const int height = fullscreen_ || ToolbarSlides() ? size_.height() : size_.height() - bar;
  Root::Get().SetPage(gfx::Rect(0, top, size_.width(), height));
}

void Browser::ControlsShown(content::Shell* shell, float shown) {
  if (selected_ && selected_->shell == shell && !selected_->ntp) {
    toolbar_asked_ = shown;
    ToolbarFollowsPage();
  }
}

void Browser::PageDragged(bool dragging) {
  page_dragging_ = dragging;
  if (dragging) {
    finger_moved_ = false;
    toolbar_held_until_ = base::TimeTicks();
  } else {
    ToolbarFollowsPage();
  }
}

// It slides with the page under the finger, and the page's compositor sends it the
// rest of its way once the finger is off.
void Browser::ToolbarFollowsPage() {
  if (!built_ || toolbar_asked_ < 0 || editing_ || finding_ || !ToolbarSlides() ||
      base::TimeTicks::Now() < toolbar_held_until_) {
    return;
  }
  if (toolbar_shown_ != toolbar_asked_) {
    toolbar_shown_ = toolbar_asked_;
    PlaceToolbar();
  }
  if (!page_dragging_ && (toolbar_shown_ == 0 || toolbar_shown_ == 1)) {
    SetPageBesideToolbar(toolbar_shown_ == 1);
  }
}

// Whether the page is laid out in the room beside the toolbar, or in the whole of
// its view. While the toolbar slides neither changes: a page is not laid out in the
// middle of a scroll.
void Browser::SetPageBesideToolbar(bool beside) {
  content::Shell* shell = selected_ ? selected_->shell.get() : nullptr;
  if (shell && shell->controls_shrink_page() != beside) {
    shell->set_controls_shrink_page(beside);
    if (content::RenderWidgetHostView* view = shell->web_contents()->GetRenderWidgetHostView()) {
      view->GetRenderWidgetHost()->SynchronizeVisualProperties();
    }
  }
}

// The toolbar shown, however far the page is scrolled, and the page told so.
void Browser::ShowToolbar() {
  toolbar_asked_ = -1;
  toolbar_held_until_ = base::TimeTicks::Now() + kToolbarHeld;
  if (ToolbarSlides() && selected_ && selected_->shell) {
    selected_->shell->web_contents()->UpdateBrowserControlsState(
        editing_ || finding_ ? cc::BrowserControlsState::kShown : cc::BrowserControlsState::kBoth,
        cc::BrowserControlsState::kShown, /*animate=*/false, std::nullopt);
    SetPageBesideToolbar(true);
    Later(kToolbarHeld.InMilliseconds() + 50, [this] { ToolbarFollowsPage(); });
  }
  if (toolbar_shown_ != 1) {
    toolbar_shown_ = 1;
    if (built_) {
      PlaceToolbar();
    }
  }
}

void Browser::LetToolbarSlide() {
  if (ToolbarSlides() && selected_ && selected_->shell) {
    selected_->shell->web_contents()->UpdateBrowserControlsState(
        cc::BrowserControlsState::kBoth, cc::BrowserControlsState::kBoth, /*animate=*/false, std::nullopt);
  }
}

void Browser::ApplyToolbarSettings() {
  ShowToolbar();
  Layout();
  if (built_) {
    toolbar_->Redraw();
  }
}

// ---- what the toolbar says of the tab --------------------------------------------------------------------------------------------

// Whether what the lists of tabs show of it is another now.
bool Browser::RefreshTab(Tab* tab) {
  if (!tab->shell) {
    return false;
  }
  content::WebContents* contents = tab->shell->web_contents();
  content::NavigationController& controller = contents->GetController();
  const std::string url = contents->GetVisibleURL().spec();
  const std::u16string title = contents->GetTitle();
  const bool loading = contents->IsLoading();
  const bool changed = tab->url != url || tab->title != title || tab->loading != loading;
  if (tab == selected_ && (tab->loading != loading || tab->url != url)) {
    // (For the log, and for whoever tries things from outside.)
    vs_syscall(VS_APP_tell, VS_TELL_URL, 0, reinterpret_cast<long>(url.c_str()), url.size(), 0, 0);
    if (tab->loading != loading) {
      vs_syscall(VS_APP_tell, VS_TELL_LOADING, 0, reinterpret_cast<long>(""), 0, loading, 0);
    }
  }
  tab->url = url;
  tab->title = title;
  tab->loading = contents->IsLoading();
  tab->can_go_back = controller.CanGoBack();
  tab->can_go_forward = controller.CanGoForward();
  // The lock for a page loaded over a connection without a certificate's error
  // only: not while another address loads, not for an error page.
  content::NavigationEntry* entry = controller.GetLastCommittedEntry();
  const bool signed_page = entry && entry == controller.GetVisibleEntry() &&
                           entry->GetPageType() == content::PAGE_TYPE_NORMAL && entry->GetURL().SchemeIsCryptographic() &&
                           entry->GetSSL().certificate;
  tab->bad_certificate = signed_page && net::IsCertStatusError(entry->GetSSL().cert_status);
  tab->secure = signed_page && !tab->bad_certificate;
  return changed;
}

bool Browser::CanGoBackIn(const Tab* tab) const {
  if (!tab) {
    return false;
  }
  if (tab->ntp) {
    return tab->shell && !tab->url.empty() && tab->url != "about:blank";
  }
  return tab->can_go_back || tab->from_ntp;
}

bool Browser::CanGoForward() const {
  return selected_ && (selected_->ntp ? selected_->shell != nullptr : selected_->can_go_forward);
}

void Browser::RefreshChrome() {
  if (!built_) {
    return;
  }
  const Tab* tab = selected_;
  toolbar_->address->Show(selected_, editing_);
  toolbar_->back->SetEnabled(CanGoBackIn(tab));
  toolbar_->forward->SetEnabled(CanGoForward());
  toolbar_->reload->SetIcon(tab && tab->loading && !tab->ntp ? Icon::kClose : Icon::kReload);
  toolbar_->reload->SetEnabled(tab && !tab->ntp);
  toolbar_->tabs->SetCount(static_cast<int>(tabs_.size()));
  toolbar_->SetProgress(tab && tab->loading && !tab->ntp && !editing_ ? tab->progress : -1);
}

void Browser::TabChanged(Tab* tab) {
  const bool changed = RefreshTab(tab);
  if (tab == selected_) {
    RefreshChrome();
  }
  if (changed) {
    if (stack_) {
      stack_->Redraw();
    }
    SaveTabsSoon();
  }
}

void Browser::TabStartedNavigation(Tab* tab) {
  if (tab == selected_) {
    KeepPicture(tab, false);  // (Of the page that is left.)
    ShowToolbar();
  }
}

void Browser::TabShowsNewPage(Tab* tab) {
  if (tab->shell) {
    tab->shell->set_controls_shrink_page(true);
  }
  if (tab == selected_) {
    page_dragging_ = false;
    ShowToolbar();
    // (It may have another view.)
    if (host_ && visible_ && !tab->ntp) {
      host_->ShowPage(tab->shell);
    }
  }
}

// ---- pictures and icons -------------------------------------------------------------------------------------------------------------

// |what| so much later, if |tab| is still in front with the page it has now.
void Browser::After(int ms, Tab* tab, std::function<void(Tab*)> what) {
  const int page = tab->observer ? tab->observer->page() : 0;
  Later(ms, [this, weak = tab->weak.GetWeakPtr(), page, what = std::move(what)] {
    if (weak && weak.get() == selected_ && !weak->ntp && weak->observer && weak->observer->page() == page) {
      what(weak.get());
    }
  });
}

void Browser::TabHasLoaded(Tab* tab) {
  SiteIcons& icons = SiteIcons::Get();
  if (icons.WantsIconOf(tab->url)) {
    After(kIconAfterLoad, tab, [url = tab->url](Tab* now) {
      SiteIcons& icons = SiteIcons::Get();
      if (now->shell && icons.WantsIconOf(url)) {
        icons.Fetch(url, now->observer->icons(), now->shell->web_contents());
      }
    });
  }
  if (icons.WantsPictureOf(tab->url)) {
    After(kPictureAfterLoad, tab, [this](Tab* now) { KeepPicture(now, false); });
  }
}

void Browser::TabIsDrawn(Tab* tab) {
  if (SiteIcons::Get().WantsPictureOf(tab->url)) {
    After(kPictureAfterDrawing, tab, [this](Tab* now) { KeepPicture(now, false); });
  }
}

bool Browser::HasTile(const std::string& url) {
  const std::string domain = DomainOf(GURL(url));
  return std::ranges::any_of(Store::Get().MostVisited(kTiles),
                             [&domain](const Page& tile) { return DomainOf(GURL(tile.url)) == domain; });
}

// The page's picture for the tile of its site, if that has one.
void Browser::KeepPicture(Tab* tab, bool always) {
  if (!tab->shell || tab->ntp || fullscreen_) {
    return;
  }
  content::NavigationEntry* entry = tab->shell->web_contents()->GetController().GetLastCommittedEntry();
  if (!entry || entry->GetPageType() != content::PAGE_TYPE_NORMAL) {
    return;
  }
  const std::string url = entry->GetURL().spec();
  if (!(always || SiteIcons::Get().WantsPictureOf(url)) || !HasTile(url)) {
    return;
  }
  CopyPage(tab, kTilePixels, [url](const SkBitmap& picture) { SiteIcons::Get().KeepPicture(picture, url); });
}

// The page as it is shown now, |pixels| wide.
void Browser::CopyPage(Tab* tab, int pixels, std::function<void(const SkBitmap&)> then) {
  if (tab->ntp || !tab->shell) {
    return;
  }
  content::RenderWidgetHostView* view = tab->shell->web_contents()->GetRenderWidgetHostView();
  if (!view || !view->IsSurfaceAvailableForCopy()) {
    return;
  }
  const gfx::Size size = view->GetViewBounds().size();
  if (size.IsEmpty()) {
    return;
  }
  view->CopyFromSurface(gfx::Rect(), gfx::Size(pixels, std::max(1, size.height() * pixels / size.width())), base::TimeDelta(),
                        base::BindOnce(
                            [](std::function<void(const SkBitmap&)> then, const content::CopyFromSurfaceResult& result) {
                              if (result.has_value() && !result->bitmap.drawsNothing()) {
                                then(result->bitmap);
                              }
                            },
                            std::move(then)));
}

// A tab's picture for its card.
void Browser::CaptureThumbnail(Tab* tab) {
  CopyPage(tab, kThumbnailPixels, [this, weak = tab->weak.GetWeakPtr()](const SkBitmap& picture) {
    if (weak) {
      weak->thumbnail = picture;
      if (stack_) {
        stack_->Redraw();
      }
    }
  });
}

void Browser::FetchIconsOf(const std::vector<std::string>& urls) {
  // By the blank page: another's own rules may forbid it what is not its.
  if (blank_ && SiteIcons::Get().WantsIconsOf(urls)) {
    SiteIcons::Get().FetchThese(urls, blank_->web_contents());
  }
}

// ---- the tabs -----------------------------------------------------------------------------------------------------------------------------

content::BrowserContext* Browser::context() const {
  return blank_ ? blank_->web_contents()->GetBrowserContext() : nullptr;
}

Tab* Browser::TabOf(content::Shell* shell) {
  for (const auto& tab : tabs_) {
    if (tab->shell == shell) {
      return tab.get();
    }
  }
  return nullptr;
}

size_t Browser::IndexOf(const Tab* tab) const {
  for (size_t i = 0; i < tabs_.size(); ++i) {
    if (tabs_[i].get() == tab) {
      return i;
    }
  }
  return tabs_.size();
}

Tab* Browser::InsertTab(std::unique_ptr<Tab> tab, size_t at) {
  Tab* raw = tab.get();
  tabs_.insert(tabs_.begin() + std::min(at, tabs_.size()), std::move(tab));
  return raw;
}

void Browser::AddShell(content::Shell* shell) {
  content::WebContents* contents = shell->web_contents();
  contents->SetUserAgentOverride(
      blink::UserAgentOverride{DesktopUserAgent(), UserAgentMetadata(DesktopUserAgent())}, false);
  contents->GetMutableRendererPrefs()->accept_languages = AcceptLanguages();
  contents->SyncRendererPrefs();
  if (!blank_) {
    blank_ = shell;
    contents->WasHidden();
    ApplyPageZoom();
    // (After content_shell has made it: the tabs make windows of their own.)
    Later(0, [this] { RestoreTabs(); });
    return;
  }
  Tab* tab = adopting_;
  const bool popup = !tab;
  if (popup) {
    tab = InsertTab(std::make_unique<Tab>(), selected_ ? IndexOf(selected_) + 1 : 0);
  }
  tab->shell = shell;
  tab->observer = std::make_unique<TabObserver>(contents, tab);
  RefreshTab(tab);
  if (popup) {
    SelectTab(tab);
  } else if (tab != selected_) {
    contents->WasHidden();
  }
}

void Browser::RemoveShell(content::Shell* shell) {
  if (shell == blank_) {
    blank_ = nullptr;
    return;
  }
  Tab* tab = TabOf(shell);
  const bool ours = closing_.erase(shell);
  if (!tab) {
    return;
  }
  tab->observer.reset();
  tab->shell = nullptr;
  if (!ours) {
    // Its page closed it (window.close()): the tab goes too, once the window is.
    Later(0, [this, weak = tab->weak.GetWeakPtr()] {
      if (weak) {
        CloseTab(weak.get());
      }
    });
  }
}

void Browser::UpdateShell(content::Shell* shell) {
  if (Tab* tab = TabOf(shell)) {
    TabChanged(tab);
  }
}

void Browser::MakeShell(Tab* tab, const GURL& url) {
  if (content::BrowserContext* browser_context = context()) {
    adopting_ = tab;
    content::Shell::CreateNewWindow(browser_context, AddressToLoad(url), nullptr, gfx::Size());
    adopting_ = nullptr;
  }
}

// A tab's page closed by the browser: the tab keeps its place if it is still in the
// list (its page opened again when it is chosen).
void Browser::ClosePage(Tab* tab) {
  content::Shell* shell = tab->shell;
  if (!shell) {
    return;
  }
  tab->observer.reset();
  tab->shell = nullptr;
  tab->loading = tab->can_go_back = tab->can_go_forward = false;
  tab->from_ntp = false;
  closing_.insert(shell);
  shell->Close();
}

void Browser::ShowSelected() {
  Tab* tab = selected_;
  if (!tab || !built_) {
    return;
  }
  ntp_->SetHidden(!tab->ntp);
  if (tab->ntp) {
    ntp_->Reload();
  } else {
    ntp_->GiveBack();
  }
  ShowToolbar();
  if (host_) {
    host_->ShowPage(tab->ntp || !visible_ ? nullptr : tab->shell.get());
  }
  PlacePage();
  RefreshChrome();
}

void Browser::SelectTab(Tab* tab) {
  if (!tab) {
    return;
  }
  CancelEditing();
  PageFieldGone();
  HideTabs();
  if (tab != selected_) {
    if (Tab* old = selected_) {
      KeepPicture(old, false);
      CaptureThumbnail(old);
      if (finding_) {
        HideFindBar();
      }
      if (fullscreen_) {
        if (old->shell) {
          old->shell->web_contents()->ExitFullscreen(true);
        }
        fullscreen_ = false;
        Layout();
      }
    }
    selected_ = tab;
    page_dragging_ = false;
  }
  tab->last_shown = base::TimeTicks::Now();
  if (!tab->shell && !tab->ntp && !tab->url.empty()) {
    MakeShell(tab, GURL(tab->url));
  }
  ShowSelected();
  // (A moment later: the picture of the page that is left is still being taken.)
  Later(400, [this] { DiscardIfNeeded(); });
  TabsChanged();
}

void Browser::DiscardIfNeeded() {
  std::vector<Tab*> live;
  for (const auto& tab : tabs_) {
    if (tab->shell && tab.get() != selected_) {
      live.push_back(tab.get());
    }
  }
  std::ranges::sort(live, [](const Tab* a, const Tab* b) { return a->last_shown < b->last_shown; });
  // (One whose page opened that of the tab in front may still have to say something
  // to it: a sign-in's window.)
  std::erase_if(live, [this](Tab* tab) {
    return selected_ && selected_->shell &&
           selected_->shell->web_contents()->GetFirstWebContentsInLiveOriginalOpenerChain() == tab->shell->web_contents();
  });
  while (!live.empty() && live.size() + 1 > MaxLiveTabs()) {
    ClosePage(live.front());
    live.erase(live.begin());
  }
}

void Browser::TabsChanged() {
  RefreshChrome();
  if (stack_) {
    stack_->Reload();
  }
  SaveTabsSoon();
}

void Browser::NewTab() {
  HideTabs();
  auto tab = std::make_unique<Tab>();
  tab->ntp = true;
  SelectTab(InsertTab(std::move(tab), tabs_.size()));
}

// A closed tab's page for "Recent tabs".
void Browser::RememberClosed(Tab* tab) {
  if (tab->HasPage()) {
    Store::Get().AddClosed(tab->url, tab->title);
  }
}

void Browser::CloseTab(Tab* tab) {
  const size_t index = IndexOf(tab);
  if (index >= tabs_.size()) {
    return;
  }
  const bool was_selected = tab == selected_;
  RememberClosed(tab);
  if (was_selected) {
    selected_ = nullptr;
    if (host_) {
      host_->ShowPage(nullptr);
    }
  }
  std::unique_ptr<Tab> gone = std::move(tabs_[index]);
  tabs_.erase(tabs_.begin() + index);
  ClosePage(gone.get());
  if (tabs_.empty()) {
    auto fresh = std::make_unique<Tab>();
    fresh->ntp = true;
    SelectTab(InsertTab(std::move(fresh), 0));
  } else if (was_selected && !stack_) {
    SelectTab(tabs_[std::min(index, tabs_.size() - 1)].get());
  } else if (was_selected) {
    // (Its page is opened when the stack is left.)
    selected_ = tabs_[std::min(index, tabs_.size() - 1)].get();
  }
  TabsChanged();
}

void Browser::CloseAllTabs() {
  for (auto it = tabs_.rbegin(); it != tabs_.rend(); ++it) {
    RememberClosed(it->get());
  }
  selected_ = nullptr;
  if (host_) {
    host_->ShowPage(nullptr);
  }
  std::vector<std::unique_ptr<Tab>> gone = std::move(tabs_);
  tabs_.clear();
  for (const auto& tab : gone) {
    ClosePage(tab.get());
  }
  NewTab();
}

void Browser::RestoreTabs() {
  if (restored_) {
    return;
  }
  LOG(WARNING) << "vs: the tabs come back";
  restored_ = true;
  // A run that ended in its first minute in front most likely ended over the page
  // it opened again: after such a run the tabs are all there, and an empty one is
  // in front.
  Store& store = Store::Get();
  // (A page given at the start, by a test: in a tab of its own.)
  const std::string open = base::CommandLine::ForCurrentProcess()->GetSwitchValueASCII("vs-open");
  if (!open.empty()) {
    tabs_.push_back(std::make_unique<Tab>());
    tabs_.back()->ntp = true;
    SelectTab(tabs_.back().get());
    NavigateToText(base::UTF8ToUTF16(open));
    return;
  }
  const bool ended_at_start = store.LastRunEndedAtStart();
  store.BeginStart();
  Later(60000, [] { Store::Get().EndStart(); });
  int selected = 0;
  for (Page& page : store.SavedTabs(&selected)) {
    auto tab = std::make_unique<Tab>();
    tab->ntp = page.url.empty();
    tab->url = std::move(page.url);
    tab->title = std::move(page.title);
    tabs_.push_back(std::move(tab));
  }
  if (tabs_.empty()) {
    tabs_.push_back(std::make_unique<Tab>());
    tabs_.back()->ntp = true;
  }
  Tab* front = tabs_[std::clamp(selected, 0, static_cast<int>(tabs_.size()) - 1)].get();
  const bool left_out = ended_at_start && !front->ntp;
  if (left_out) {
    LOG(WARNING) << "vs: the last run ended at its start: an empty tab is in front, not the page that was";
    front = tabs_.back().get();
    if (!front->ntp) {
      tabs_.push_back(std::make_unique<Tab>());
      front = tabs_.back().get();
      front->ntp = true;
    }
  }
  SelectTab(front);
  if (pending_.is_valid()) {
    NavigateToUrl(std::exchange(pending_, GURL()));
  }
  if (left_out) {
    ShowNotice(L("Venetium closed unexpectedly: the page was not opened again"));
  }
  Updater::Get().Start();
}

void Browser::SaveTabsNow() {
  if (!restored_) {
    return;
  }
  std::vector<Page> pages;
  for (const auto& tab : tabs_) {
    pages.push_back(tab->HasPage() ? Page{tab->url, tab->title} : Page());
  }
  Store::Get().SaveTabs(pages, static_cast<int>(IndexOf(selected_)));
}

void Browser::SaveTabsSoon() {
  if (!save_scheduled_) {
    save_scheduled_ = true;
    Later(2000, [this] {
      save_scheduled_ = false;
      SaveTabsNow();
    });
  }
}

// ---- going somewhere ------------------------------------------------------------------------------------------------------------------------------

void Browser::NavigateToUrl(const GURL& url) {
  Tab* tab = selected_;
  if (!restored_) {
    pending_ = url;
    return;
  }
  if (!tab || !url.is_valid()) {
    return;
  }
  if (tab->shell) {
    tab->ntp = false;
    tab->shell->LoadURL(AddressToLoad(url));
  } else {
    const bool from_ntp = tab->ntp;
    tab->ntp = false;
    tab->url = url.spec();
    MakeShell(tab, url);
    tab->from_ntp = from_ntp;
  }
  ShowSelected();
}

void Browser::NavigateToText(const std::u16string& text) {
  if (text.empty()) {
    return;
  }
  const GURL url = UrlForText(text);
  if (LooksLikeAddress(text) && text.find(u"://") == std::u16string::npos) {
    SetTypedAddress(AddressToLoad(url));  // (By http, if https is not answered.)
  }
  NavigateToUrl(url);
}

void Browser::OpenInNewTab(const GURL& url) {
  auto tab = std::make_unique<Tab>();
  tab->url = url.spec();
  tab->title = DisplayUrl(tab->url);
  InsertTab(std::move(tab), selected_ ? IndexOf(selected_) + 1 : 0);
  TabsChanged();
  ShowNotice(L("Opened in a new tab"));
}

void Browser::OpenInNewTabAndSelect(const std::string& url) {
  HideTabs();
  auto tab = std::make_unique<Tab>();
  tab->ntp = true;
  SelectTab(InsertTab(std::move(tab), selected_ ? IndexOf(selected_) + 1 : 0));
  NavigateToText(base::UTF8ToUTF16(url));
}

void Browser::OpenRecentTab(const std::string& url) {
  Store::Get().RemoveClosed(url);
  OpenInNewTabAndSelect(url);
}

void Browser::GoBack() {
  CancelEditing();
  Tab* tab = selected_;
  if (!tab) {
    return;
  }
  if (tab->ntp) {
    if (CanGoBackIn(tab)) {
      tab->ntp = false;
      ShowSelected();
    }
  } else if (tab->can_go_back && tab->shell) {
    tab->shell->GoBackOrForward(-1);
  } else if (tab->from_ntp) {
    tab->ntp = true;
    ShowSelected();
  }
}

void Browser::GoForward() {
  CancelEditing();
  Tab* tab = selected_;
  if (!tab) {
    return;
  }
  if (tab->ntp) {
    if (tab->shell) {
      tab->ntp = false;
      ShowSelected();
    }
  } else if (tab->can_go_forward && tab->shell) {
    tab->shell->GoBackOrForward(1);
  }
}

void Browser::ReloadOrStop() {
  CancelEditing();
  Tab* tab = selected_;
  if (!tab || tab->ntp || !tab->shell) {
    return;
  }
  if (tab->loading) {
    tab->shell->Stop();
  } else {
    tab->shell->Reload();
  }
}

void Browser::GoHome() {
  CancelEditing();
  Tab* tab = selected_;
  if (!tab) {
    return;
  }
  if (finding_) {
    HideFindBar();
  }
  const std::string home = Store::Get().home_page();
  if (!home.empty()) {
    NavigateToText(base::UTF8ToUTF16(home));
    return;
  }
  if (!tab->ntp) {
    KeepPicture(tab, true);
    tab->ntp = true;
    ShowSelected();
  }
}

// ---- the address bar -----------------------------------------------------------------------------------------------------------------------------------

void Browser::Edit() {
  if (!editing_) {
    BeginEditing();
  }
}

void Browser::BeginEditing() {
  if (finding_) {
    HideFindBar();
  }
  PageFieldGone();
  editing_ = true;
  typed_ = false;
  connected_ahead_.clear();
  ShowToolbar();
  Tab* tab = selected_;
  // (A search's page: the words, to be changed.)
  std::u16string text = tab && tab->HasPage() ? base::UTF8ToUTF16(tab->url) : std::u16string();
  if (tab && tab->secure && !text.empty()) {
    text = Store::Get().SearchQueryOf(tab->url).value_or(text);
  }
  Field* field = toolbar_->address->field();
  field->text = text;
  toolbar_->SetEditing(true);
  ShowSuggestions();
  shade_->SetHidden(false);
  RefreshChrome();
  Layout();
  field->Begin(true);
}

void Browser::EndEditing() {
  if (!editing_) {
    return;
  }
  editing_ = false;
  LetToolbarSlide();
  toolbar_->SetEditing(false);
  shade_->SetHidden(true);
  suggestions_->SetHidden(true);
  suggestions_->SetRows({});
  RefreshChrome();
  Layout();
}

void Browser::CancelEditing() {
  if (editing_) {
    toolbar_->address->field()->End();
    EndEditing();
  }
}

// While one types, a connection to where the letters lead: to a page of the history
// or a bookmark whose address they begin, else to the search engine.
void Browser::AddressTyped() {
  typed_ = true;
  ShowSuggestions();
  const std::u16string text = base::i18n::ToLower(Trimmed(toolbar_->address->field()->text));
  if (text.size() < 2) {
    return;
  }
  for (const Page& page : Store::Get().PagesMatching(text, 6)) {
    if (DisplayUrl(page.url).starts_with(text)) {
      ConnectAhead(GURL(page.url));
      return;
    }
  }
  if (!LooksLikeAddress(text)) {
    ConnectAhead(UrlForText(text));
  }
}

void Browser::ConnectAhead(const GURL& url) {
  content::BrowserContext* browser_context = context();
  if (!browser_context || !url.SchemeIsHTTPOrHTTPS()) {
    return;
  }
  const std::string server = url::SchemeHostPort(url).Serialize();
  if (connected_ahead_.size() >= kMostConnectedAhead || !connected_ahead_.insert(server).second) {
    return;
  }
  browser_context->GetDefaultStoragePartition()->GetNetworkContext()->PreconnectSockets(
      /*num_streams=*/1, url.GetWithEmptyPath(), network::mojom::CredentialsMode::kInclude,
      net::NetworkAnonymizationKey::CreateSameSite(net::SchemefulSite(url)), /*network_restrictions_id=*/std::nullopt,
      net::MutableNetworkTrafficAnnotationTag(), /*keepalive_config=*/std::nullopt, mojo::NullRemote());
}

// Before one types, the sites visited most (which are on the new tab page as tiles,
// under this).
void Browser::ShowSuggestions() {
  const std::u16string text = typed_ ? Trimmed(toolbar_->address->field()->text) : std::u16string();
  Store& store = Store::Get();
  std::vector<Row> rows;
  auto add = [&rows, &text](std::function<void(Painter&, const gfx::Rect&)> icon, const std::u16string& title,
                            const std::u16string& detail, bool site, Action tap) {
    Row row;
    row.height = P(kSuggestionHeight);
    // (What was typed is bold where it is in an address.)
    const size_t at = site && !text.empty() ? base::i18n::ToLower(detail).find(base::i18n::ToLower(text)) : std::u16string::npos;
    const size_t end = at == std::u16string::npos ? 0 : at + text.size();
    row.draw = [icon, title, detail, site, at = end ? at : 0, end](Painter& painter, const gfx::Rect& box, bool pressed) {
      const Palette& c = Colors();
      if (pressed) {
        painter.Fill(box, c.highlight);
      }
      icon(painter, gfx::Rect(box.x() + P(13), box.y(), P(16), box.height()));
      const int left = box.x() + P(42), width = box.right() - left - P(10), middle = box.y() + box.height() / 2;
      painter.Text(title, {16}, c.text, gfx::Rect(left, middle - P(21), width, P(22)));
      painter.Marked(detail, {13}, site ? c.link : c.secondary_text, at, end, {13, true}, c.link,
                     gfx::Rect(left, middle + P(1), width, P(18)));
      painter.Fill(gfx::Rect(box.x(), box.bottom() - 1, box.width(), 1), c.divider);
    };
    row.tap = std::move(tap);
    rows.push_back(std::move(row));
  };
  auto plain = [](Icon icon) {
    return [icon](Painter& painter, const gfx::Rect& box) { DrawIcon(painter, icon, 16, Colors().field_icon, box); };
  };
  if (!text.empty()) {
    if (LooksLikeAddress(text)) {
      add(plain(Icon::kGlobe), text, L("Go to address"), false, [this, text] {
        CancelEditing();
        NavigateToText(text);
      });
    }
    add(plain(Icon::kSearch), text, L("%@ search", base::UTF8ToUTF16(Store::SearchEngines()[store.search_engine()])), false,
        [this, text] {
          CancelEditing();
          NavigateToUrl(GURL(Store::Get().SearchUrl(text)));
        });
  }
  std::vector<Page> pages;
  if (!text.empty()) {
    pages = store.PagesMatching(text, 6);
  } else if (selected_ && !selected_->ntp) {
    pages = store.MostVisited(6);
  }
  for (const Page& page : pages) {
    add([url = page.url](Painter& painter, const gfx::Rect& box) { SiteIcons::Get().Draw(painter, url, 16, box); },
        page.Name(), DisplayUrl(page.url), true, [this, url = page.url] {
          CancelEditing();
          NavigateToUrl(GURL(url));
        });
  }
  suggestions_->SetHidden(rows.empty());
  suggestions_->ScrollTo(0);
  suggestions_->SetRows(std::move(rows));
}

// ---- a page's field -----------------------------------------------------------------------------------------------------------------------------------------

void Browser::EditInPage(const std::u16string& text, bool lines) {
  if (editing_ || finding_ || !built_) {
    return;
  }
  Field* field = input_->text;
  field->lines = lines;
  field->text = text;
  input_->SetHidden(false);
  ShowToolbar();
  Layout();
  field->Begin(false);
}

void Browser::PageFieldGone() {
  caret_ = gfx::Rect();
  if (input_ && !input_->hidden()) {
    input_->text->End();
    input_->SetHidden(true);
    LetToolbarSlide();
    Layout();
  }
}

void Browser::CaretMoved(const gfx::Rect& caret) {
  if (caret != caret_ && input_ && !input_->hidden()) {
    caret_ = caret;
    PlacePage();
  } else {
    caret_ = caret;
  }
}

// ---- find in page ------------------------------------------------------------------------------------------------------------------------------------------

void Browser::ShowFindBar() {
  Tab* tab = selected_;
  if (!tab || tab->ntp || !tab->shell) {
    return;
  }
  PageFieldGone();
  finding_ = true;
  ShowToolbar();
  find_bar_->SetCount(std::u16string());
  find_bar_->SetHidden(false);
  Layout();
  find_bar_->text->Begin(true);
  Find(true, true);
}

void Browser::HideFindBar() {
  if (!finding_) {
    return;
  }
  finding_ = false;
  LetToolbarSlide();
  find_bar_->text->End();
  find_bar_->SetHidden(true);
  if (selected_ && selected_->shell) {
    selected_->shell->web_contents()->StopFinding(content::STOP_FIND_ACTION_CLEAR_SELECTION);
  }
  Layout();
}

void Browser::Find(bool forward, bool fresh) {
  content::WebContents* contents = selected_ && selected_->shell ? selected_->shell->web_contents() : nullptr;
  if (!contents) {
    return;
  }
  const std::u16string text = find_bar_->text->text;
  if (text.empty()) {
    contents->StopFinding(content::STOP_FIND_ACTION_CLEAR_SELECTION);
    find_bar_->SetCount(std::u16string());
    return;
  }
  auto options = blink::mojom::FindOptions::New();
  options->forward = forward;
  options->new_session = fresh;
  options->find_match = true;
  contents->Find(++find_request_, text, std::move(options), /*skip_delay=*/false);
}

void Browser::FindReply(content::Shell* shell, int matches, int active) {
  if (finding_ && selected_ && selected_->shell == shell) {
    find_bar_->SetCount(base::NumberToString16(matches ? active : 0) + u"/" + base::NumberToString16(matches));
  }
}

// ---- the menu and what it opens ---------------------------------------------------------------------------------------------------------------------------------

View* Browser::AddOverlay(std::unique_ptr<View> overlay) {
  View* view = Root::Get().window()->Add(std::move(overlay));
  // (The notices stay in front.)
  for (View* front : {static_cast<View*>(notice_), static_cast<View*>(volume_box_)}) {
    if (front) {
      Root::Get().window()->Add(Root::Get().window()->Take(front));
    }
  }
  return view;
}

void Browser::ForgetSelection() {
  if (selected_ && selected_->shell) {
    selected_->shell->web_contents()->CollapseSelection();
  }
}

void Browser::ShowMenu() {
  CancelEditing();
  gfx::Rect anchor = toolbar_->menu->bounds();
  anchor.set_origin(toolbar_->menu->OriginInWindow());
  OpenMenu(anchor);
}

void Browser::ShowHistory() {
  OpenHistory();
}
void Browser::ShowBookmarks() {
  OpenBookmarks();
}
void Browser::ShowRecentTabs() {
  OpenRecentTabs();
}
void Browser::ShowSettings() {
  OpenSettings();
}
void Browser::ShowClearData() {
  OpenClearData();
}
void Browser::ShowAbout() {
  OpenAbout();
}
void Browser::ShowLog() {
  OpenLog();
}

void Browser::ShowUpdate() {
  Updater::Get().GoOn();
}

void Browser::ShowDownloads() {
  OpenDownloads();
}

void Browser::ExitIfDone() {
  if (!Downloads::Get().Running()) {
    Exit();
    return;
  }
  Ask(L("Files are still being downloaded"), std::u16string(), {{L("Cancel"), {}}, {L("Exit"), [this] { Exit(); }, true}}, nullptr,
      /*in_colors=*/true);
}

void Browser::WhenFree(Action action) {
  waiting_.push_back(std::move(action));
  // (Never at once: whoever asks may be within something of the engine's.)
  if (!waiting_timer_.IsRunning()) {
    waiting_timer_.Start(FROM_HERE, base::Milliseconds(1), base::BindOnce(&Browser::TryWaiting, base::Unretained(this)));
  }
}

void Browser::TryWaiting() {
  if (waiting_.empty()) {
    return;
  }
  const bool covered =
      std::ranges::any_of(Root::Get().window()->children(), [](const auto& view) { return view->AsOverlay() != nullptr; });
  if (!covered && !editing_ && !Root::Get().field() && visible_ && built_) {
    Action action = std::move(waiting_.front());
    waiting_.erase(waiting_.begin());
    action();
  }
  if (!waiting_.empty()) {
    waiting_timer_.Start(FROM_HERE, base::Milliseconds(700), base::BindOnce(&Browser::TryWaiting, base::Unretained(this)));
  }
}

void Browser::PageWasFile(content::WebContents* contents) {
  const auto tab = std::ranges::find_if(
      tabs_, [contents](const auto& one) { return one->shell && one->shell->web_contents() == contents; });
  const content::NavigationEntry* entry = contents->GetController().GetLastCommittedEntry();
  if (tab == tabs_.end() || (entry && !entry->IsInitialEntry())) {
    return;
  }
  // (Not from within the navigation that turned out to be a file's.)
  Later(0, [this, weak = (*tab)->weak.GetWeakPtr()] {
    Tab* tab = weak.get();
    if (!tab) {
      return;
    }
    tab->url.clear();
    LOG(WARNING) << "vs: a tab opened for a file: " << (tab->from_ntp || tabs_.size() < 2 ? "as before" : "it goes");
    if (!tab->from_ntp && tabs_.size() > 1) {
      tab->title.clear();
      CloseTab(tab);
      return;
    }
    tab->ntp = true;
    tab->loading = false;
    TabsChanged();
    if (tab == selected_) {
      ShowSelected();
    }
  });
}

bool Browser::IsBookmarked() const {
  return selected_ && !selected_->ntp && Store::Get().IsBookmarked(selected_->url);
}

void Browser::ToggleBookmark() {
  Tab* tab = selected_;
  if (!tab || !tab->HasPage()) {
    return;
  }
  Store& store = Store::Get();
  if (store.IsBookmarked(tab->url)) {
    store.RemoveBookmark(tab->url);
    ShowNotice(L("Bookmark removed"));
  } else {
    store.AddBookmark(tab->url, tab->title);
    ShowNotice(L("Bookmarked"));
  }
}

bool Browser::IsDesktopSite() const {
  if (!selected_ || selected_->ntp || !selected_->shell) {
    return Store::Get().desktop_by_default();
  }
  return Store::Get().DesktopForSite(DomainOf(selected_->shell->web_contents()->GetLastCommittedURL()));
}

void Browser::ToggleDesktopSite() {
  Tab* tab = selected_;
  if (!tab || tab->ntp || !tab->shell) {
    return;
  }
  content::WebContents* contents = tab->shell->web_contents();
  const GURL url = contents->GetLastCommittedURL();
  const std::string site = DomainOf(url);
  const bool desktop = !Store::Get().DesktopForSite(site);
  Store::Get().SetDesktopForSite(site, desktop);
  content::NavigationController& controller = contents->GetController();
  content::NavigationEntry* entry = controller.GetLastCommittedEntry();
  if (!entry || entry->IsInitialEntry()) {
    return;
  }
  entry->SetIsOverridingUserAgent(desktop);
  const GURL phones = desktop ? url : PhonesAddress(url);
  if (phones != url) {
    content::NavigationController::LoadURLParams params(phones);
    params.should_replace_current_entry = true;
    params.transition_type = ui::PAGE_TRANSITION_RELOAD;
    controller.LoadURLWithParams(params);
    return;
  }
  // The address asked for at first: the one a site sent on from is where it chooses
  // between its pages.
  controller.LoadOriginalRequestURL();
}

void Browser::ApplyAdBlock() {
  SetAdBlockEnabled(Store::Get().ad_block());
  SetAdsAllowedSites(Store::Get().AdsAllowed());
}

bool Browser::IsAdBlockOn() const {
  if (!selected_ || selected_->ntp || !selected_->shell) {
    return Store::Get().ad_block();
  }
  return Store::Get().AdBlockForHost(SiteOf(selected_->shell->web_contents()->GetLastCommittedURL()));
}

void Browser::ToggleAdBlockForSite() {
  Tab* tab = selected_;
  if (!tab || tab->ntp || !tab->shell) {
    return;
  }
  Store& store = Store::Get();
  const bool block = !IsAdBlockOn();
  if (block && !store.ad_block()) {
    store.set_ad_block(true);
  }
  store.SetAdBlockForHost(SiteOf(tab->shell->web_contents()->GetLastCommittedURL()), block);
  ApplyAdBlock();
  ShowNotice(block ? L("Ads blocked on this site") : L("Ads allowed on this site"));
  tab->shell->Reload();
}

// (As on iOS 5, which has nothing to share with either.)
void Browser::Share() {
  if (selected_ && selected_->HasPage()) {
    CopyText(selected_->url);
    ShowNotice(L("Link copied"));
  }
}

void Browser::ApplySiteSettings() {
  for (const auto& tab : tabs_) {
    if (tab->shell) {
      tab->shell->web_contents()->OnWebPreferencesChanged();
    }
  }
}

void Browser::ApplyPageZoom() {
  if (content::BrowserContext* browser_context = context()) {
    content::HostZoomMap::GetDefaultForBrowserContext(browser_context)
        ->SetDefaultZoomLevel(blink::ZoomFactorToZoomLevel(Store::Get().page_zoom() / 100.0));
  }
}

void Browser::ApplyLanguage() {
  const std::string languages = AcceptLanguages();
  if (content::BrowserContext* browser_context = context()) {
    browser_context->GetDefaultStoragePartition()->GetNetworkContext()->SetAcceptLanguage(languages);
  }
  for (const auto& tab : tabs_) {
    if (tab->shell) {
      content::WebContents* contents = tab->shell->web_contents();
      contents->GetMutableRendererPrefs()->accept_languages = languages;
      contents->SyncRendererPrefs();
    }
  }
  ApplyTheme();
  TabsChanged();
}

void Browser::ShowTabs() {
  if (stack_) {
    HideTabs();
    return;
  }
  CancelEditing();
  if (finding_) {
    HideFindBar();
  }
  std::unique_ptr<TabStack> stack = MakeTabStack();
  stack_ = stack.get();
  stack_->SetFrame(gfx::Rect(size_));
  AddOverlay(std::move(stack));
  if (selected_) {
    CaptureThumbnail(selected_);
  }
  stack_->Reload();
}

void Browser::HideTabs() {
  if (!stack_) {
    return;
  }
  TabStack* stack = stack_;
  stack_ = nullptr;
  stack->Discard();
  // (The tab in front was closed in it: its neighbour's page is opened now.)
  if (selected_ && !selected_->ntp && !selected_->shell && !selected_->url.empty()) {
    Later(0, [this] {
      if (!stack_ && selected_ && !selected_->shell && !selected_->ntp) {
        SelectTab(selected_);
      }
    });
  } else {
    ShowSelected();
  }
}

void Browser::ClearData(bool history, bool site_data, bool cache) {
  if (history) {
    Store::Get().ClearHistory();
    Store::Get().ClearClosed();
    SiteIcons::Get().Clear();
    if (ntp_) {
      ntp_->Reload();
    }
  }
  content::BrowserContext* browser_context = context();
  if (browser_context && (history || site_data)) {
    browser_context->GetDefaultStoragePartition()->GetNetworkContext()->ClearNetworkingHistoryBetween(
        base::Time(), base::Time::Max(), base::DoNothing());
  }
  if (!browser_context || (!site_data && !cache)) {
    return;
  }
  content::BrowsingDataRemover::DataType types = 0;
  if (site_data) {
    types |= content::BrowsingDataRemover::DATA_TYPE_ON_STORAGE_PARTITION & ~content::BrowsingDataRemover::DATA_TYPE_CACHE;
  }
  if (cache) {
    types |= content::BrowsingDataRemover::DATA_TYPE_CACHE;
  }
  browser_context->GetBrowsingDataRemover()->Remove(base::Time(), base::Time::Max(), types,
                                                    content::BrowsingDataRemover::ORIGIN_TYPE_UNPROTECTED_WEB);
}

void Browser::ShowVolume(int volume) {
  if (!built_) {
    return;
  }
  volume_box_->SetVolume(volume);
  volume_fade_.Stop();
  volume_box_->SetAlpha(1);
  if (volume_box_->hidden()) {
    volume_box_->SetHidden(false);
    Layout();
  }
  volume_timer_.Start(FROM_HERE, base::Milliseconds(1200), base::BindOnce([](Browser* self) {
                        self->volume_fade_.Run(300, [self](float at) { self->volume_box_->SetAlpha(1 - at); },
                                               [self] { self->volume_box_->SetHidden(true); });
                      }, base::Unretained(this)));
}

void Browser::ShowNotice(const std::u16string& text) {
  if (!built_) {
    return;
  }
  notice_->SetText(text);
  notice_fade_.Stop();
  notice_->SetAlpha(1);
  notice_->SetHidden(false);
  Layout();
  notice_timer_.Start(FROM_HERE, base::Seconds(3), base::BindOnce([](Browser* self) { self->notice_->SetHidden(true); },
                                                                  base::Unretained(this)));
}

// ---- fullscreen and the program's life ------------------------------------------------------------------------------------------------------------------------------

void Browser::SetFullscreen(content::Shell* shell, bool fullscreen) {
  if (!selected_ || selected_->shell != shell || fullscreen_ == fullscreen) {
    return;
  }
  CancelEditing();
  if (finding_) {
    HideFindBar();
  }
  fullscreen_ = fullscreen;
  Layout();
  ShowToolbar();
}

void Browser::SetVisible(bool visible) {
  if (visible == visible_) {
    return;
  }
  visible_ = visible;
  if (!visible) {
    // (Whatever ends the program from here on is not its start's doing.)
    Store::Get().EndStart();
    SaveTabsNow();
    Store::Get().Flush();
    if (content::BrowserContext* browser_context = context()) {
      content::StoragePartition* partition = browser_context->GetDefaultStoragePartition();
      partition->Flush();
      partition->GetCookieManagerForBrowserProcess()->FlushCookieStore(base::DoNothing());
    }
  }
  if (selected_ && host_) {
    host_->ShowPage(visible && !selected_->ntp ? selected_->shell.get() : nullptr);
  }
  if (visible) {
    Root::Get().PlacesChanged();
  }
}

void Browser::Exit() {
  static bool leaving = false;
  if (std::exchange(leaving, true)) {
    return;
  }
  auto leave = [] { vs_syscall(VS_APP_exit, 0, 0, 0, 0, 0, 0); };
  Store::Get().EndStart();
  SaveTabsNow();
  Store::Get().Flush();
  content::BrowserContext* browser_context = context();
  if (!browser_context) {
    leave();
    return;
  }
  content::StoragePartition* partition = browser_context->GetDefaultStoragePartition();
  partition->Flush();
  partition->GetCookieManagerForBrowserProcess()->FlushCookieStore(base::BindOnce([] {
    // (Of what the pages store there is no word when it is written.)
    Later(200, [] { vs_syscall(VS_APP_exit, 0, 0, 0, 0, 0, 0); });
  }));
  Later(2000, leave);
}

bool Browser::Back() {
  // What lies over the page goes first.
  const auto& views = Root::Get().window()->children();
  for (size_t i = views.size(); i-- > 0;) {
    if (auto* overlay = views[i]->AsOverlay(); overlay && !views[i]->hidden()) {
      overlay->GoBack();
      return true;
    }
  }
  if (stack_) {
    HideTabs();
    return true;
  }
  if (editing_) {
    CancelEditing();
    return true;
  }
  if (finding_) {
    HideFindBar();
    return true;
  }
  if (!input_->hidden()) {
    host_->LeaveField();
    PageFieldGone();
    return true;
  }
  if (fullscreen_ && selected_ && selected_->shell) {
    selected_->shell->web_contents()->ExitFullscreen(true);
    return true;
  }
  if (CanGoBackIn(selected_)) {
    GoBack();
    return true;
  }
  return false;
}

void Browser::Do(const std::string& name) {
  static const struct {
    const char* name;
    void (Browser::*what)();
  } kCommands[] = {
      {"menu", &Browser::ShowMenu},         {"tabs", &Browser::ShowTabs},
      {"newtab", &Browser::NewTab},         {"home", &Browser::GoHome},
      {"back", &Browser::GoBack},           {"forward", &Browser::GoForward},
      {"history", &Browser::ShowHistory},   {"bookmarks", &Browser::ShowBookmarks},
      {"settings", &Browser::ShowSettings}, {"find", &Browser::ShowFindBar},
      {"bookmark", &Browser::ToggleBookmark}, {"desktop", &Browser::ToggleDesktopSite},
      {"adblock", &Browser::ToggleAdBlockForSite}, {"address", &Browser::Edit},
      {"recent", &Browser::ShowRecentTabs}, {"cleardata", &Browser::ShowClearData},
      {"about", &Browser::ShowAbout},       {"log", &Browser::ShowLog},
      {"cancel", &Browser::CancelEditing},  {"share", &Browser::Share},
      {"closefind", &Browser::HideFindBar}, {"closeall", &Browser::CloseAllTabs},
      {"exit", &Browser::Exit},             {"update", &Browser::ShowUpdate},
      {"downloads", &Browser::ShowDownloads},
  };
  for (const auto& command : kCommands) {
    if (name == command.name) {
      (this->*command.what)();
      return;
    }
  }
  const size_t colon = name.find(':');
  const std::string word = name.substr(0, colon), rest = colon == std::string::npos ? "" : name.substr(colon + 1);
  Store& store = Store::Get();
  if (word == "close") {
    CloseTab(selected_);
  } else if (word == "judge") {
    const std::u16string text = base::UTF8ToUTF16(rest);
    LOG(WARNING) << "vs: " << (LooksLikeAddress(text) ? "an address: " : "a search: ") << UrlForText(text).spec();
  } else if (word == "bottom" || word == "top") {
    store.set_toolbar_at_bottom(word == "bottom");
    ApplyToolbarSettings();
  } else if (word == "hide" || word == "stay") {
    store.set_hide_toolbar_on_scroll(word == "hide");
    ApplyToolbarSettings();
  } else if (word == "dark" || word == "light") {
    store.set_dark_theme(word == "dark");
    ApplyTheme();
  } else if (word == "panel") {
    int panel = 0;
    base::StringToInt(rest, &panel);
    ntp_->ShowPanel(panel);
  } else if (word == "language") {
    SetChosenLanguage(rest);
    ApplyLanguage();
  } else if (word == "redraw") {
    // (All anew: what was moved and what was drawn are to be the same.)
    Root::Get().Invalidate(gfx::Rect(size_));
  } else if (word == "row") {
    // (The row of a list in front with these words.)
    if (!TapRow(Root::Get().window(), base::UTF8ToUTF16(rest))) {
      LOG(WARNING) << "vs: no row " << rest;
    }
  } else if (word == "command" || word == "cancelsheet" || word == "sheetdone") {
    Overlay* front = nullptr;
    for (const auto& view : Root::Get().window()->children()) {
      front = view->AsOverlay() ? view->AsOverlay() : front;
    }
    const std::u16string words = word == "command" ? base::UTF8ToUTF16(rest) : word == "sheetdone" ? L("Done") : L("Cancel");
    if (!front || !front->Press(words)) {
      LOG(WARNING) << "vs: nothing to press: " << words;
    }
  } else if (word == "answer") {
    int index = 0;
    base::StringToInt(rest, &index);
    // (The one in front: a notice may lie over it.)
    Overlay* question = nullptr;
    for (const auto& view : Root::Get().window()->children()) {
      if (view->AsOverlay()) {
        question = view->AsOverlay();
      }
    }
    if (question) {
      question->Choose(static_cast<size_t>(index));
    } else {
      LOG(WARNING) << "vs: no question";
    }
  } else if (word == "volume") {
    // (The phone's keys: 0 to 16.)
    int volume = 0;
    base::StringToInt(rest, &volume);
    ShowVolume(volume);
  } else if (word == "notice") {
    ShowNotice(base::UTF8ToUTF16(rest));
  } else {
    LOG(WARNING) << "vs: no command " << name;
  }
}

}  // namespace venetium
