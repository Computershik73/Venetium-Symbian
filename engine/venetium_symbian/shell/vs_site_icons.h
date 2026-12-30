// Copyright 2026 The Venetium-symbian Authors. GPL-3.0 (see LICENSE).
//
// The sites' icons and pictures of their pages, for the new tab page, the tabs
// and the lists (as the iOS port's vi_site_icons): one of each a site, in files
// beside the history. The engine fetches the icons and decodes them.
#ifndef VENETIUM_SYMBIAN_SHELL_VS_SITE_ICONS_H_
#define VENETIUM_SYMBIAN_SHELL_VS_SITE_ICONS_H_

#include <functional>
#include <list>
#include <set>
#include <string>
#include <vector>

#include "base/memory/weak_ptr.h"
#include "base/no_destructor.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "url/gurl.h"
#include "venetium_symbian/shell/vs_ui.h"

namespace content {
class WebContents;
}

namespace venetium {

class SiteIcons {
 public:
  static SiteIcons& Get();

  // When an icon or a picture came in.
  Action on_change;

  // The icon of |url|'s site, up to 96 pixels square, and the picture of the page
  // of it that was left last, 3 to 2; empty where there is none.
  SkBitmap IconOf(const std::string& url);
  SkBitmap PictureOf(const std::string& url);
  // The icon |size| points large in the middle of |box|, else a globe.
  void Draw(Painter& painter, const std::string& url, float size, const gfx::Rect& box);

  // There is none yet, or an old one, and none was asked for in this run.
  bool WantsIconOf(const std::string& url);
  bool WantsPictureOf(const std::string& url);
  // The first of |candidates| there is.
  void Fetch(const std::string& url, const std::vector<GURL>& candidates, content::WebContents* contents);
  // For sites visited before there were icons here: asked where most have one, a
  // few at a time.
  bool WantsIconsOf(const std::vector<std::string>& urls);
  void FetchThese(const std::vector<std::string>& urls, content::WebContents* contents);

  void KeepPicture(const SkBitmap& picture, const std::string& url);
  void ForgetPictures() { pictures_.clear(); }
  void Clear();

 private:
  friend class base::NoDestructor<SiteIcons>;
  using Kept = std::list<std::pair<std::string, SkBitmap>>;
  SiteIcons();
  ~SiteIcons();
  SkBitmap ImageOf(const std::string& url, const char* type, Kept& kept, size_t most, std::set<std::string>& without);
  void FetchOf(const std::string& site, std::vector<GURL> candidates, size_t index, bool guess,
               base::WeakPtr<content::WebContents> contents, Action then);
  void KeepIcon(const SkBitmap& bitmap, const std::string& site, bool guess);
  std::string FirstToGuess(const std::vector<std::string>& urls);
  void Changed();

  Kept icons_, pictures_;
  std::set<std::string> without_icon_, without_picture_, asked_, guessed_, rows_;
};

}  // namespace venetium

#endif  // VENETIUM_SYMBIAN_SHELL_VS_SITE_ICONS_H_
