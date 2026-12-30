// Copyright 2026 The Venetium-symbian Authors. GPL-3.0 (see LICENSE).

#include "venetium_symbian/shell/vs_store.h"

#include <stdlib.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <unordered_map>
#include <utility>

#include "base/files/file_util.h"
#include "base/i18n/case_conversion.h"
#include "base/strings/escape.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_split.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "url/gurl.h"
#include "venetium_symbian/shell/vs_ui.h"

namespace venetium {

namespace {

constexpr size_t kMostHistory = 1000, kMostClosed = 10;

struct Engine {
  const char* name;
  const char* url;  // and the query
};
constexpr Engine kEngines[] = {
    {"Google", "https://www.google.com/search?q="},
    {"Яндекс", "https://yandex.ru/search/?text="},
    {"DuckDuckGo", "https://duckduckgo.com/?q="},
    {"Bing", "https://www.bing.com/search?q="},
};

std::string Clean(std::string text) {
  for (char& c : text) {
    if (c == '\t' || c == '\n' || c == '\r') {
      c = ' ';
    }
  }
  return text;
}

// All of it is there or the old one is.
void Write(const std::string& name, const std::string& text) {
  const std::string path = Store::PathOf(name), part = path + ".part";
  if (base::WriteFile(base::FilePath(part), text)) {
    rename(part.c_str(), path.c_str());
  }
}

std::vector<Page> ReadPages(const char* name) {
  std::string text;
  std::vector<Page> pages;
  base::ReadFileToString(base::FilePath(Store::PathOf(name)), &text);
  for (std::string_view line : base::SplitStringPiece(text, "\n", base::KEEP_WHITESPACE, base::SPLIT_WANT_NONEMPTY)) {
    const std::vector<std::string_view> parts = base::SplitStringPiece(line, "\t", base::KEEP_WHITESPACE, base::SPLIT_WANT_ALL);
    if (parts.size() < 4) {
      continue;
    }
    Page page;
    page.url = std::string(parts[0]);
    base::StringToDouble(parts[1], &page.time);
    base::StringToInt(parts[2], &page.count);
    page.title = base::UTF8ToUTF16(parts[3]);
    pages.push_back(std::move(page));
  }
  return pages;
}

bool MoreVisited(const Page& a, const Page& b) {
  return a.count != b.count ? a.count > b.count : a.time > b.time;
}

}  // namespace

std::u16string Page::Name() const {
  return title.empty() ? base::UTF8ToUTF16(url) : title;
}

std::string HostOf(const std::string& url) {
  const size_t scheme = url.find("://");
  if (scheme == std::string::npos) {
    return std::string();
  }
  std::string host = url.substr(scheme + 3, url.find_first_of("/?#", scheme + 3) - scheme - 3);
  host = host.substr(host.rfind('@') == std::string::npos ? 0 : host.rfind('@') + 1);
  const size_t port = host.rfind(':');
  if (port != std::string::npos && host.find(']', port) == std::string::npos) {
    host.resize(port);
  }
  return host.starts_with("www.") ? host.substr(4) : host;
}

// static
Store& Store::Get() {
  static base::NoDestructor<Store> store;
  return *store;
}

// static
std::string Store::PathOf(const std::string& name) {
  const char* home = getenv("VENETIUM_HOME");
  return base::StrCat({home ? home : "", "/profile/", name});
}

Store::Store() {
  std::string text;
  base::ReadFileToString(base::FilePath(PathOf("settings")), &text);
  for (const std::string& line : base::SplitString(text, "\n", base::KEEP_WHITESPACE, base::SPLIT_WANT_NONEMPTY)) {
    const size_t is = line.find('=');
    if (is != std::string::npos) {
      settings_[line.substr(0, is)] = line.substr(is + 1);
    }
  }
  history_ = ReadPages("history");
  bookmarks_ = ReadPages("bookmarks");
  closed_ = ReadPages("closed");
}

Store::~Store() = default;

// ---- settings ---------------------------------------------------------------------------------------------

std::string Store::Text(const std::string& name) {
  base::AutoLock hold(lock_);
  const auto it = settings_.find(name);
  return it == settings_.end() ? std::string() : it->second;
}

void Store::SetText(const std::string& name, const std::string& text) {
  std::string all;
  {
    base::AutoLock hold(lock_);
    if (text.empty()) {
      settings_.erase(name);
    } else {
      settings_[name] = Clean(text);
    }
    for (const auto& [key, value] : settings_) {
      base::StrAppend(&all, {key, "=", value, "\n"});
    }
  }
  Write("settings", all);
}

std::vector<std::string> Store::List(const char* name) {
  return base::SplitString(Text(name), " ", base::TRIM_WHITESPACE, base::SPLIT_WANT_NONEMPTY);
}

void Store::SetListed(const char* name, const std::string& one, bool listed) {
  if (one.empty()) {
    return;
  }
  std::vector<std::string> all = List(name);
  std::erase(all, one);
  if (listed) {
    all.push_back(one);
  }
  SetText(name, base::JoinString(all, " "));
}

// static
std::vector<std::string> Store::SearchEngines() {
  std::vector<std::string> names;
  for (const Engine& engine : kEngines) {
    names.push_back(engine.name);
  }
  return names;
}

int Store::search_engine() {
  int index = 0;
  base::StringToInt(Text("search"), &index);
  return index >= 0 && index < static_cast<int>(std::size(kEngines)) ? index : 0;
}

void Store::set_search_engine(int index) {
  SetText("search", index ? base::NumberToString(index) : "");
}

std::string Store::SearchUrl(const std::u16string& query) {
  return kEngines[search_engine()].url + base::EscapeQueryParamValue(base::UTF16ToUTF8(query), true);
}

// (The page the engine answers with has more in its address, and Google's is of
// one's own country: the same path and the same parameter are what counts.)
std::optional<std::u16string> Store::SearchQueryOf(const std::string& url) {
  const GURL page(url), search(SearchUrl(u"q"));
  if (!page.SchemeIsHTTPOrHTTPS()) {
    return std::nullopt;
  }
  const std::string host = HostOf(url), wanted = HostOf(search.spec());
  if (wanted == "google.com" ? !host.starts_with("google.") : host != wanted) {
    return std::nullopt;
  }
  auto path = [](const GURL& of) { return base::TrimString(of.path(), "/", base::TRIM_TRAILING); };
  if (path(page) != path(search)) {
    return std::nullopt;
  }
  const std::string_view name = search.query().substr(0, search.query().find('='));
  std::u16string query;
  for (std::string_view part : base::SplitStringPiece(page.query(), "&", base::KEEP_WHITESPACE, base::SPLIT_WANT_NONEMPTY)) {
    const size_t is = part.find('=');
    if (is == std::string_view::npos) {
      continue;
    }
    const std::string_view key = part.substr(0, is), value = part.substr(is + 1);
    if (key == name) {
      query = base::UTF8ToUTF16(base::UnescapeURLComponent(
          value, base::UnescapeRule::REPLACE_PLUS_WITH_SPACE | base::UnescapeRule::SPACES |
                     base::UnescapeRule::URL_SPECIAL_CHARS_EXCEPT_PATH_SEPARATORS | base::UnescapeRule::PATH_SEPARATORS));
    } else if ((key == "tbm" || key == "udm") && !value.empty()) {
      // (Of pictures, of news...: its address says more than its words.)
      return std::nullopt;
    }
  }
  return query.empty() ? std::nullopt : std::make_optional(query);
}

// A site's own choice is kept in one of two lists: whichever the default is not.
bool Store::DesktopForSite(const std::string& site) {
  const bool all = desktop_by_default();
  const std::vector<std::string> listed = List(all ? "phone-sites" : "desktop-sites");
  return (std::ranges::find(listed, site) != listed.end()) != all;
}

void Store::SetDesktopForSite(const std::string& site, bool desktop) {
  SetListed("desktop-sites", site, desktop);
  SetListed("phone-sites", site, !desktop);
}

bool Store::AdBlockForHost(const std::string& host) {
  if (!ad_block()) {
    return false;
  }
  const std::vector<std::string> allowed = List("ads-allowed");
  return std::ranges::find(allowed, host) == allowed.end();
}

void Store::SetAdBlockForHost(const std::string& host, bool block) {
  SetListed("ads-allowed", host, !block);
}

void Store::set_home_page(const std::string& url) {
  SetText("home", std::string(base::TrimWhitespaceASCII(url, base::TRIM_ALL)));
}

// static
std::vector<int> Store::ZoomChoices() {
  return {50, 67, 75, 80, 90, 100, 110, 125, 150, 175, 200};
}

int Store::page_zoom() {
  int zoom = 100;
  base::StringToInt(Text("zoom"), &zoom);
  return zoom >= 25 && zoom <= 500 ? zoom : 100;
}

void Store::set_page_zoom(int percent) {
  SetText("zoom", percent == 100 ? "" : base::NumberToString(percent));
}

bool Store::HasEngineFile(const std::string& name) {
  return base::PathExists(base::FilePath(PathOf(name)));
}

void Store::SetEngineFile(const std::string& name, bool present) {
  if (present) {
    base::WriteFile(base::FilePath(PathOf(name)), "");
  } else {
    unlink(PathOf(name).c_str());
  }
}

std::string Store::EngineFlags() {
  std::string flags;
  base::ReadFileToString(base::FilePath(PathOf("flags")), &flags);
  return flags;
}

void Store::SetEngineFlags(const std::string& flags) {
  const std::string_view trimmed = base::TrimWhitespaceASCII(flags, base::TRIM_ALL);
  if (trimmed.empty()) {
    SetEngineFile("flags", false);
  } else {
    base::WriteFile(base::FilePath(PathOf("flags")), base::StrCat({trimmed, "\n"}));
  }
}

// (The program keeps the log, beside its folder or on the phone's E:.)
std::string Store::LogTail(size_t bytes) {
  for (const char* path : {"/e/Venetium/venetium.log", "/venetium.log"}) {
    std::string text;
    if (base::ReadFileToString(base::FilePath(path), &text)) {
      if (text.size() > bytes) {
        text.erase(0, text.size() - bytes);
        text.erase(0, text.find('\n') + 1);
      }
      return text;
    }
  }
  return std::string();
}

// ---- history ------------------------------------------------------------------------------------------------

void Store::SavePages(const std::vector<Page>& pages, const char* name) {
  std::string text;
  for (const Page& page : pages) {
    base::StrAppend(&text, {Clean(page.url), "\t", base::NumberToString(static_cast<int64_t>(page.time)), "\t",
                            base::NumberToString(page.count), "\t", Clean(base::UTF16ToUTF8(page.title)), "\n"});
  }
  Write(name, text);
}

Page* Store::Visited(const std::string& url) {
  for (Page& page : history_) {
    if (page.url == url) {
      return &page;
    }
  }
  return nullptr;
}

// (A page's navigations and its title come one after another.)
void Store::SaveHistorySoon() {
  if (!history_changed_) {
    history_changed_ = true;
    Later(3000, [this] { Flush(); });
  }
}

void Store::Flush() {
  if (history_changed_) {
    history_changed_ = false;
    SavePages(history_, "history");
  }
}

void Store::AddVisit(const std::string& url, const std::u16string& title) {
  if (url.empty() || url.size() > 4000) {
    return;
  }
  Page page;
  if (Page* known = Visited(url)) {
    page = std::move(*known);
    history_.erase(history_.begin() + (known - history_.data()));
  }
  page.url = url;
  if (!title.empty()) {
    page.title = title;
  }
  page.count++;
  page.time = NowSeconds();
  history_.insert(history_.begin(), std::move(page));
  if (history_.size() > kMostHistory) {
    history_.resize(kMostHistory);
  }
  SaveHistorySoon();
}

void Store::SetTitle(const std::string& url, const std::u16string& title) {
  Page* page = Visited(url);
  if (page && !title.empty() && page->title != title) {
    page->title = title;
    SaveHistorySoon();
  }
}

void Store::RemoveFromHistory(const std::string& url) {
  if (std::erase_if(history_, [&](const Page& page) { return page.url == url; })) {
    SaveHistorySoon();
  }
}

void Store::ClearHistory() {
  SetText("hidden-tiles", "");
  history_.clear();
  SaveHistorySoon();
}

void Store::HideFromMostVisited(const std::string& url) {
  SetListed("hidden-tiles", HostOf(url), true);
}

std::vector<Page> Store::MostVisited(size_t limit) {
  const std::vector<std::string> hidden = List("hidden-tiles");
  std::unordered_map<std::string, const Page*> sites;
  for (const Page& page : history_) {
    if (!page.url.starts_with("http")) {
      continue;
    }
    const std::string host = HostOf(page.url);
    if (host.empty() || std::ranges::find(hidden, host) != hidden.end()) {
      continue;
    }
    const Page*& best = sites[host];
    if (!best || page.count > best->count) {
      best = &page;
    }
  }
  std::vector<Page> pages;
  for (const auto& [host, page] : sites) {
    pages.push_back(*page);
  }
  std::ranges::sort(pages, MoreVisited);
  if (pages.size() > limit) {
    pages.resize(limit);
  }
  return pages;
}

// ---- bookmarks ------------------------------------------------------------------------------------------------

bool Store::IsBookmarked(const std::string& url) const {
  return std::ranges::any_of(bookmarks_, [&](const Page& page) { return page.url == url; });
}

void Store::AddBookmark(const std::string& url, const std::u16string& title) {
  if (url.empty() || IsBookmarked(url)) {
    return;
  }
  bookmarks_.insert(bookmarks_.begin(), Page{url, title, NowSeconds(), 0});
  SavePages(bookmarks_, "bookmarks");
}

void Store::RemoveBookmark(const std::string& url) {
  std::erase_if(bookmarks_, [&](const Page& page) { return page.url == url; });
  SavePages(bookmarks_, "bookmarks");
}

std::vector<Page> Store::PagesMatching(const std::u16string& text, size_t limit) {
  std::vector<Page> found;
  const std::u16string wanted = base::i18n::ToLower(text);
  const std::string wanted8 = base::UTF16ToUTF8(wanted);
  auto look = [&](const Page& page) {
    if (std::ranges::any_of(found, [&](const Page& one) { return one.url == page.url; })) {
      return;
    }
    if (base::ToLowerASCII(page.url).find(wanted8) != std::string::npos ||
        base::i18n::ToLower(page.title).find(wanted) != std::u16string::npos) {
      found.push_back(page);
    }
  };
  for (const Page& page : bookmarks_) {
    if (found.size() < limit) {
      look(page);
    }
  }
  std::vector<const Page*> by_count;
  for (const Page& page : history_) {
    by_count.push_back(&page);
  }
  std::ranges::sort(by_count, [](const Page* a, const Page* b) { return MoreVisited(*a, *b); });
  for (const Page* page : by_count) {
    if (found.size() >= limit) {
      break;
    }
    look(*page);
  }
  return found;
}

// ---- tabs -------------------------------------------------------------------------------------------------------

void Store::SaveTabs(const std::vector<Page>& tabs, int selected) {
  std::vector<Page> pages = tabs;
  for (size_t i = 0; i < pages.size(); ++i) {
    pages[i].count = static_cast<int>(i) == selected;
  }
  SavePages(pages, "tabs");
}

std::vector<Page> Store::SavedTabs(int* selected) {
  std::vector<Page> tabs = ReadPages("tabs");
  *selected = 0;
  for (size_t i = 0; i < tabs.size(); ++i) {
    if (tabs[i].count) {
      *selected = static_cast<int>(i);
    }
    tabs[i].count = 0;
  }
  return tabs;
}

void Store::AddClosed(const std::string& url, const std::u16string& title) {
  if (url.empty() || url == "about:blank") {
    return;
  }
  std::erase_if(closed_, [&](const Page& page) { return page.url == url; });
  closed_.insert(closed_.begin(), Page{url, title, NowSeconds(), 0});
  if (closed_.size() > kMostClosed) {
    closed_.resize(kMostClosed);
  }
  SavePages(closed_, "closed");
}

void Store::RemoveClosed(const std::string& url) {
  if (std::erase_if(closed_, [&](const Page& page) { return page.url == url; })) {
    SavePages(closed_, "closed");
  }
}

void Store::ClearClosed() {
  closed_.clear();
  SavePages(closed_, "closed");
}

}  // namespace venetium
