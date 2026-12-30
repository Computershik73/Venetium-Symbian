// Copyright 2026 The Venetium-symbian Authors. GPL-3.0 (see LICENSE).

#include "venetium_symbian/shell/vs_site_icons.h"

#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cstdlib>
#include <optional>
#include <utility>

#include "base/files/file_util.h"
#include "base/functional/bind.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/thread_pool.h"
#include "base/time/time.h"
#include "content/public/browser/web_contents.h"
#include "skia/ext/image_operations.h"
#include "third_party/skia/include/core/SkCanvas.h"
#include "ui/gfx/codec/jpeg_codec.h"
#include "ui/gfx/codec/png_codec.h"
#include "ui/gfx/geometry/size.h"
#include "venetium_symbian/shell/vs_look.h"
#include "venetium_symbian/shell/vs_store.h"

namespace venetium {

namespace {

// An icon is kept as large as this at the most, and asked for so where a page has
// it in any size; larger ones than the last are not taken in.
constexpr int kMostPixels = 64, kAskedPixels = 64, kLargestPixels = 512;
constexpr int kPictureWidth = 220;
// After so long an icon, or that there is none, is looked at anew; and a picture.
constexpr double kIconAge = 14 * 24 * 3600, kPictureAge = 24 * 3600;
constexpr size_t kRowsAtOnce = 2;

// A site: its host without "www.", "m." or "mobile.", which have the same icon;
// empty for an address that is none of the web's. It names a file.
std::string SiteOf(const std::string& url) {
  if (!url.starts_with("http")) {
    return std::string();
  }
  std::string host = base::ToLowerASCII(HostOf(url));
  for (const char* prefix : {"m.", "mobile."}) {
    if (host.starts_with(prefix) && host.size() > strlen(prefix) + 3) {
      host.erase(0, strlen(prefix));
      break;
    }
  }
  if (host.size() > 200 || host.find_first_of("/\\:*?\"<>|") != std::string::npos || host.starts_with(".")) {
    return std::string();
  }
  return host;
}

std::string Folder() {
  static const base::NoDestructor<std::string> folder([] {
    const std::string path = Store::PathOf("sites");
    mkdir(path.c_str(), 0755);
    return path;
  }());
  return *folder;
}

std::string PathOf(const std::string& site, const char* type) {
  return Folder() + "/" + site + type;
}

std::optional<double> AgeOf(const std::string& path) {
  struct stat info;
  if (stat(path.c_str(), &info) != 0) {
    return std::nullopt;
  }
  return NowSeconds() - info.st_mtime;
}

base::SequencedTaskRunner* Files() {
  static const base::NoDestructor<scoped_refptr<base::SequencedTaskRunner>> files(
      base::ThreadPool::CreateSequencedTaskRunner({base::MayBlock(), base::TaskPriority::BEST_EFFORT}));
  return files->get();
}

// |age|: how old it is to be from the start.
void WriteSoon(const std::string& path, std::vector<uint8_t> bytes, double age) {
  Files()->PostTask(FROM_HERE, base::BindOnce(
                                   [](const base::FilePath& to, std::vector<uint8_t> what, double age) {
                                     const base::FilePath beside = to.AddExtension("new");
                                     if (base::WriteFile(beside, what)) {
                                       if (age > 0) {
                                         const base::Time then = base::Time::Now() - base::Seconds(age);
                                         base::TouchFile(beside, then, then);
                                       }
                                       base::ReplaceFile(beside, to, nullptr);
                                     }
                                   },
                                   base::FilePath(path), std::move(bytes), age));
}

SkBitmap Resized(const SkBitmap& bitmap, int width, int height) {
  if (bitmap.width() == width && bitmap.height() == height) {
    return bitmap;
  }
  return skia::ImageOperations::Resize(bitmap, skia::ImageOperations::RESIZE_GOOD, std::max(1, width), std::max(1, height));
}

// Of the pictures in one icon's file the smallest that is large enough, else the
// largest.
SkBitmap Chosen(const std::vector<SkBitmap>& bitmaps) {
  const SkBitmap* best = nullptr;
  for (const SkBitmap& bitmap : bitmaps) {
    if (bitmap.drawsNothing() || bitmap.width() < 8 || bitmap.height() < 8) {
      continue;
    }
    if (!best || (best->width() < 48 ? bitmap.width() > best->width()
                                     : bitmap.width() >= 48 && bitmap.width() < best->width())) {
      best = &bitmap;
    }
  }
  if (!best) {
    return SkBitmap();
  }
  const int side = std::max(best->width(), best->height());
  return side <= kMostPixels ? *best
                             : Resized(*best, best->width() * kMostPixels / side, best->height() * kMostPixels / side);
}

// Made for a white page: on the dark theme's ground it could not be seen.
bool IsDarkOnNothing(const SkBitmap& icon) {
  constexpr int kSide = 16;
  const SkBitmap little = Resized(icon, kSide, kSide);
  int seen = 0, light = 0;
  for (int y = 0; y < kSide; ++y) {
    for (int x = 0; x < kSide; ++x) {
      const SkColor c = little.getColor(x, y);
      if (SkColorGetA(c) >= 128) {
        ++seen;
        light += (2 * SkColorGetR(c) + 5 * SkColorGetG(c) + SkColorGetB(c)) / 8;
      }
    }
  }
  return seen > 0 && seen < kSide * kSide * 9 / 10 && light < 70 * seen;
}

// Where in a page's |picture| the part for its tile begins: its top, unless there
// is next to nothing in it (a place for an advertisement that did not come); then
// the first part below that has something to show. In the picture's widths.
float BeginningOfPart(const SkBitmap& picture, float part) {
  constexpr int kAcross = 48, kSeen = 12;
  const int down = kAcross * picture.height() / picture.width();
  const int rows = static_cast<int>(kAcross * part);
  if (down <= rows || down > 16 * kAcross) {
    return 0;
  }
  const SkBitmap little = Resized(picture, kAcross, down);
  auto grey = [&little](int x, int y) {
    const SkColor c = little.getColor(x, y);
    return static_cast<int>(2 * SkColorGetR(c) + 5 * SkColorGetG(c) + SkColorGetB(c)) / 8;
  };
  // How much there is in the rows above each: differences one would see.
  std::vector<int> above(down + 1, 0);
  for (int y = 0; y < down; ++y) {
    int row = 0;
    for (int x = 1; x < kAcross; ++x) {
      const int here = grey(x, y);
      row += std::abs(here - grey(x - 1, y)) > kSeen;
      row += y > 0 && std::abs(here - grey(x, y - 1)) > kSeen;
    }
    above[y + 1] = above[y] + row;
  }
  int most = 0;
  for (int y = 0; y + rows <= down; ++y) {
    most = std::max(most, above[y + rows] - above[y]);
  }
  if (above[rows] * 3 >= most) {
    return 0;
  }
  int y = 0;
  while (y + rows < down && (above[y + rows] - above[y]) * 5 < most * 4) {
    ++y;
  }
  return static_cast<float>(y) / kAcross;
}

}  // namespace

// static
SiteIcons& SiteIcons::Get() {
  static base::NoDestructor<SiteIcons> icons;
  return *icons;
}

SiteIcons::SiteIcons() = default;
SiteIcons::~SiteIcons() = default;

SkBitmap SiteIcons::ImageOf(const std::string& url, const char* type, Kept& kept, size_t most,
                            std::set<std::string>& without) {
  const std::string site = SiteOf(url);
  if (site.empty() || without.contains(site)) {
    return SkBitmap();
  }
  for (auto it = kept.begin(); it != kept.end(); ++it) {
    if (it->first == site) {
      kept.splice(kept.begin(), kept, it);
      return kept.front().second;
    }
  }
  // (Written here by ourselves; an empty file: the site has none.)
  SkBitmap bitmap;
  const std::optional<std::vector<uint8_t>> bytes = base::ReadFileToBytes(base::FilePath(PathOf(site, type)));
  if (bytes && !bytes->empty()) {
    bitmap = type[1] == 'p' ? gfx::PNGCodec::Decode(*bytes) : gfx::JPEGCodec::Decode(*bytes);
  }
  if (bitmap.drawsNothing()) {
    without.insert(site);
    return SkBitmap();
  }
  bitmap.setImmutable();
  kept.emplace_front(site, bitmap);
  if (kept.size() > most) {
    kept.pop_back();
  }
  return bitmap;
}

SkBitmap SiteIcons::IconOf(const std::string& url) {
  return ImageOf(url, ".png", icons_, 40, without_icon_);
}

SkBitmap SiteIcons::PictureOf(const std::string& url) {
  return ImageOf(url, ".jpg", pictures_, 8, without_picture_);
}

void SiteIcons::Draw(Painter& painter, const std::string& url, float points, const gfx::Rect& box) {
  const SkBitmap icon = IconOf(url);
  const Palette& c = Colors();
  if (icon.drawsNothing()) {
    DrawIcon(painter, Icon::kGlobe, points, c.field_icon, box);
    return;
  }
  // (The size it is drawn in, kept as others are.)
  const int size = P(points);
  const std::string key = SiteOf(url) + " " + base::NumberToString(size) + (c.dark ? " dark" : "");
  SkBitmap sized;
  for (const auto& [name, bitmap] : icons_) {
    if (name == key) {
      sized = bitmap;
    }
  }
  if (sized.drawsNothing()) {
    sized.allocN32Pixels(size, size);
    sized.eraseColor(SK_ColorTRANSPARENT);
    SkCanvas canvas(sized);
    Painter in(&canvas);
    gfx::Rect inside(size, size);
    if (c.dark && IsDarkOnNothing(icon)) {
      in.Round(gfx::RectF(size, size), size / 6.f, Rgb(0xe8e8e8));
      inside.Inset(size / 10);
    }
    in.Image(Resized(icon, inside.width(), inside.height()), inside);
    sized.setImmutable();
    icons_.emplace_front(key, sized);
    if (icons_.size() > 40) {
      icons_.pop_back();
    }
  }
  painter.Image(sized, gfx::Rect(box.x() + (box.width() - size) / 2, box.y() + (box.height() - size) / 2, size, size));
}

bool SiteIcons::WantsIconOf(const std::string& url) {
  const std::string site = SiteOf(url);
  if (site.empty() || asked_.contains(site)) {
    return false;
  }
  const std::optional<double> age = AgeOf(PathOf(site, ".png"));
  return !age || *age > kIconAge;
}

bool SiteIcons::WantsPictureOf(const std::string& url) {
  const std::string site = SiteOf(url);
  if (site.empty()) {
    return false;
  }
  const std::optional<double> age = AgeOf(PathOf(site, ".jpg"));
  return !age || *age > kPictureAge;
}

void SiteIcons::Changed() {
  if (on_change) {
    on_change();
  }
}

void SiteIcons::KeepIcon(const SkBitmap& bitmap, const std::string& site, bool guess) {
  std::optional<std::vector<uint8_t>> png = gfx::PNGCodec::EncodeBGRASkBitmap(bitmap, /*discard_transparency=*/false);
  if (!png) {
    return;
  }
  std::erase_if(icons_, [&site](const auto& one) { return one.first == site || one.first.starts_with(site + " "); });
  SkBitmap kept = bitmap;
  kept.setImmutable();
  icons_.emplace_front(site, kept);
  without_icon_.erase(site);
  WriteSoon(PathOf(site, ".png"), std::move(*png), guess ? kIconAge : 0);
  Changed();
}

void SiteIcons::Fetch(const std::string& url, const std::vector<GURL>& candidates, content::WebContents* contents) {
  const std::string site = SiteOf(url);
  if (!site.empty() && contents) {
    asked_.insert(site);
    FetchOf(site, candidates, 0, false, contents->GetWeakPtr(), {});
  }
}

void SiteIcons::FetchOf(const std::string& site, std::vector<GURL> candidates, size_t index, bool guess,
                        base::WeakPtr<content::WebContents> contents, Action then) {
  if (!contents || index >= candidates.size()) {
    // (None of them: so says an empty file, for the time an icon is kept. A page
    // that went away meanwhile says nothing.)
    if (contents && !candidates.empty() && !AgeOf(PathOf(site, ".png"))) {
      WriteSoon(PathOf(site, ".png"), {}, guess ? kIconAge : 0);
    }
    if (then) {
      then();
    }
    return;
  }
  const GURL url = candidates[index];
  contents->DownloadImage(
      url, /*is_favicon=*/true, gfx::Size(kAskedPixels, kAskedPixels), kLargestPixels, /*bypass_cache=*/false,
      base::BindOnce(
          [](std::string site, std::vector<GURL> candidates, size_t index, bool guess,
             base::WeakPtr<content::WebContents> contents, Action then, int, int, const GURL&,
             const std::vector<SkBitmap>& bitmaps, const std::vector<gfx::Size>&) {
            const SkBitmap chosen = Chosen(bitmaps);
            if (!chosen.drawsNothing()) {
              Get().KeepIcon(chosen, site, guess);
              if (then) {
                then();
              }
              return;
            }
            Get().FetchOf(site, std::move(candidates), index + 1, guess, contents, std::move(then));
          },
          site, candidates, index, guess, contents, then));
}

std::string SiteIcons::FirstToGuess(const std::vector<std::string>& urls) {
  for (const std::string& url : urls) {
    const std::string site = SiteOf(url);
    if (!site.empty() && !asked_.contains(site) && !rows_.contains(site) && !guessed_.contains(site)) {
      const std::optional<double> age = AgeOf(PathOf(site, ".png"));
      if (!age || *age > 2 * kIconAge) {
        return url;
      }
    }
  }
  return std::string();
}

bool SiteIcons::WantsIconsOf(const std::vector<std::string>& urls) {
  return !FirstToGuess(urls).empty();
}

void SiteIcons::FetchThese(const std::vector<std::string>& urls, content::WebContents* contents) {
  while (contents && rows_.size() < kRowsAtOnce) {
    const std::string url = FirstToGuess(urls);
    if (url.empty()) {
      return;
    }
    const std::string site = SiteOf(url);
    rows_.insert(site);
    GURL::Replacements https;
    https.SetSchemeStr("https");
    const GURL root = GURL(url).ReplaceComponents(https).GetWithEmptyPath();
    base::WeakPtr<content::WebContents> weak = contents->GetWeakPtr();
    Action go_on = [this, urls, site, weak] {
      if (rows_.erase(site)) {
        guessed_.insert(site);
        FetchThese(urls, weak.get());
      }
    };
    // (No answer comes from a page that is gone meanwhile.)
    Later(20000, go_on);
    FetchOf(site, {root.Resolve("/apple-touch-icon.png"), root.Resolve("/favicon.ico")}, 0, true, weak, go_on);
  }
}

void SiteIcons::KeepPicture(const SkBitmap& picture, const std::string& url) {
  const std::string site = SiteOf(url);
  if (site.empty() || picture.width() < 60 || picture.height() < 40) {
    return;
  }
  // The page's top, 3 to 2, or what is below it if that is empty.
  const int width = std::min(picture.width(), kPictureWidth), height = width * 2 / 3;
  const int top = static_cast<int>(width * BeginningOfPart(picture, 2.f / 3));
  SkBitmap kept;
  kept.allocN32Pixels(width, height, /*isOpaque=*/true);
  kept.eraseColor(SK_ColorWHITE);
  SkCanvas canvas(kept);
  Painter painter(&canvas);
  painter.Image(picture, gfx::Rect(0, -top, width, picture.height() * width / picture.width()));
  kept.setImmutable();
  std::optional<std::vector<uint8_t>> jpeg = gfx::JPEGCodec::Encode(kept, 75);
  if (!jpeg) {
    return;
  }
  std::erase_if(pictures_, [&site](const auto& one) { return one.first == site; });
  pictures_.emplace_front(site, kept);
  if (pictures_.size() > 8) {
    pictures_.pop_back();
  }
  without_picture_.erase(site);
  WriteSoon(PathOf(site, ".jpg"), std::move(*jpeg), 0);
  Changed();
}

void SiteIcons::Clear() {
  icons_.clear();
  pictures_.clear();
  without_icon_.clear();
  without_picture_.clear();
  asked_.clear();
  guessed_.clear();
  Files()->PostTask(FROM_HERE, base::BindOnce(
                                   [](const std::string& folder) {
                                     std::vector<std::string> names;
                                     if (DIR* dir = opendir(folder.c_str())) {
                                       while (dirent* entry = readdir(dir)) {
                                         names.push_back(entry->d_name);
                                       }
                                       closedir(dir);
                                     }
                                     for (const std::string& name : names) {
                                       unlink((folder + "/" + name).c_str());
                                     }
                                   },
                                   Folder()));
  Changed();
}

}  // namespace venetium
