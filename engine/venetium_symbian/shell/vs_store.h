// Copyright 2026 The Venetium-symbian Authors. GPL-3.0 (see LICENSE).
//
// What the interface keeps between runs (as the iOS port's vi_store): the
// settings, the history, the bookmarks, the tabs as they were last and those
// closed lately. Text files in Venetium's folder, a line for each thing.
#ifndef VENETIUM_SYMBIAN_SHELL_VS_STORE_H_
#define VENETIUM_SYMBIAN_SHELL_VS_STORE_H_

#include <map>
#include <optional>
#include <string>
#include <vector>

#include "base/no_destructor.h"
#include "base/synchronization/lock.h"

namespace venetium {

// A page of the history, a bookmark or a tab.
struct Page {
  std::string url;
  std::u16string title;
  double time = 0;
  int count = 0;  // visits
  // The title, else the address.
  std::u16string Name() const;
};

// "example.com" of "https://www.example.com/a".
std::string HostOf(const std::string& url);

class Store {
 public:
  static Store& Get();

  // --- settings (any thread may read them) ---
  static std::vector<std::string> SearchEngines();
  int search_engine();
  void set_search_engine(int index);
  std::string SearchUrl(const std::u16string& query);
  // What |url| is a search for, if it is such a page of the engine chosen.
  std::optional<std::u16string> SearchQueryOf(const std::string& url);

  std::string language() { return Text("language"); }
  void set_language(const std::string& code) { SetText("language", code); }

  bool desktop_by_default() { return Flag("desktop"); }
  void set_desktop_by_default(bool on) { SetFlag("desktop", on); }
  // A site is a registrable domain.
  bool DesktopForSite(const std::string& site);
  void SetDesktopForSite(const std::string& site, bool desktop);

  bool ad_block() { return !Flag("ads"); }
  void set_ad_block(bool on) { SetFlag("ads", !on); }
  bool AdBlockForHost(const std::string& host);
  void SetAdBlockForHost(const std::string& host, bool block);
  std::vector<std::string> AdsAllowed() { return List("ads-allowed"); }

  std::vector<std::string> CertExceptions() { return List("trusted"); }
  void AddCertException(const std::string& site) { SetListed("trusted", site, true); }
  void RemoveCertException(const std::string& site) { SetListed("trusted", site, false); }

  bool dark_theme() { return Flag("dark"); }
  void set_dark_theme(bool on) { SetFlag("dark", on); }
  bool toolbar_at_bottom() { return Flag("bottom"); }
  void set_toolbar_at_bottom(bool on) { SetFlag("bottom", on); }
  bool hide_toolbar_on_scroll() { return Flag("hide"); }
  void set_hide_toolbar_on_scroll(bool on) { SetFlag("hide", on); }
  // "": the new tab page.
  std::string home_page() { return Text("home"); }
  void set_home_page(const std::string& url);
  static std::vector<int> ZoomChoices();
  int page_zoom();
  void set_page_zoom(int percent);
  bool javascript() { return !Flag("no-javascript"); }
  void set_javascript(bool on) { SetFlag("no-javascript", !on); }
  bool images() { return !Flag("no-images"); }
  void set_images(bool on) { SetFlag("no-images", !on); }
  bool block_popups() { return !Flag("popups"); }
  void set_block_popups(bool on) { SetFlag("popups", !on); }

  // "Clear browsing data": what was checked last time (0 history, 1 site data, 2 cache).
  bool ClearChecked(int what) { return Text("keep-" + std::string(1, static_cast<char>('0' + what))).empty(); }
  void SetClearChecked(int what, bool checked) {
    SetText("keep-" + std::string(1, static_cast<char>('0' + what)), checked ? "" : "1");
  }

  // What a part of the browser keeps for itself, by a name of its own ("update-...").
  std::string Kept(const std::string& name) { return Text(name); }
  void KeepNote(const std::string& name, const std::string& text) { SetText(name, text); }

  // --- the engine's own files: "jitless", "nogpu", "flags" (vs_main.cc) ---
  bool HasEngineFile(const std::string& name);
  void SetEngineFile(const std::string& name, bool present);
  std::string EngineFlags();
  void SetEngineFlags(const std::string& flags);
  std::string LogTail(size_t bytes);

  // --- history: newest first ---
  void AddVisit(const std::string& url, const std::u16string& title);
  void SetTitle(const std::string& url, const std::u16string& title);
  const std::vector<Page>& history() const { return history_; }
  void RemoveFromHistory(const std::string& url);
  void ClearHistory();
  // One a site.
  std::vector<Page> MostVisited(size_t limit);
  void HideFromMostVisited(const std::string& url);

  // --- bookmarks: newest first ---
  bool IsBookmarked(const std::string& url) const;
  void AddBookmark(const std::string& url, const std::u16string& title);
  void RemoveBookmark(const std::string& url);
  const std::vector<Page>& bookmarks() const { return bookmarks_; }
  // Bookmarks first, then the pages visited most.
  std::vector<Page> PagesMatching(const std::u16string& text, size_t limit);

  // --- tabs ("" for a new tab page) ---
  void SaveTabs(const std::vector<Page>& tabs, int selected);
  std::vector<Page> SavedTabs(int* selected);
  // The run before ended in its first minute: a page that ends the program as it
  // loads would do so each time.
  bool LastRunEndedAtStart() { return HasEngineFile("starting"); }
  void BeginStart() { SetEngineFile("starting", true); }
  void EndStart() { SetEngineFile("starting", false); }

  void AddClosed(const std::string& url, const std::u16string& title);
  void RemoveClosed(const std::string& url);
  void ClearClosed();
  const std::vector<Page>& closed() const { return closed_; }

  // Now, not soon.
  void Flush();

  static std::string PathOf(const std::string& name);

 private:
  friend class base::NoDestructor<Store>;
  Store();
  ~Store();
  bool Flag(const char* name) { return !Text(name).empty(); }
  void SetFlag(const char* name, bool on) { SetText(name, on ? "1" : ""); }
  std::string Text(const std::string& name);
  void SetText(const std::string& name, const std::string& text);
  std::vector<std::string> List(const char* name);
  void SetListed(const char* name, const std::string& one, bool listed);
  Page* Visited(const std::string& url);
  void SaveHistorySoon();
  void SavePages(const std::vector<Page>& pages, const char* name);

  base::Lock lock_;
  std::map<std::string, std::string> settings_;
  std::vector<Page> history_, bookmarks_, closed_;
  bool history_changed_ = false;
};

}  // namespace venetium

#endif  // VENETIUM_SYMBIAN_SHELL_VS_STORE_H_
