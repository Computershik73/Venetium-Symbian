// Copyright 2026 The Venetium-symbian Authors. GPL-3.0 (see LICENSE).

#include "venetium_symbian/shell/vs_disks.h"

#include <algorithm>
#include <array>
#include <memory>
#include <string_view>
#include <utility>

#include "base/compiler_specific.h"
#include "base/files/file_util.h"
#include "base/functional/bind.h"
#include "base/logging.h"
#include "base/no_destructor.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/thread_pool.h"
#include "third_party/icu/source/i18n/unicode/numfmt.h"
#include "venetium_symbian/shell/vs_store.h"
#include "venetium_symbian/shell/vs_strings.h"

extern "C" long vs_syscall(long n, long a, long b, long c, long d, long e, long f);

namespace venetium {

std::vector<VsDrive> Drives() {
  std::array<VsDrive, 8> drives = {};
  const long count = vs_syscall(VS_APP_drives, reinterpret_cast<long>(drives.data()), drives.size(), 0, 0, 0, 0);
  return std::vector<VsDrive>(drives.begin(), drives.begin() + std::clamp<long>(count, 0, drives.size()));
}

std::optional<VsDrive> DriveOf(char letter) {
  for (const VsDrive& drive : Drives()) {
    if (drive.letter == letter) {
      return drive;
    }
  }
  return std::nullopt;
}

std::optional<VsDrive> DriveFor(const char* setting) {
  const std::string chosen = Store::Get().Kept(setting);
  std::vector<VsDrive> drives = Drives();
  if (drives.empty()) {
    return std::nullopt;
  }
  for (const VsDrive& drive : drives) {
    if (chosen.size() == 1 && drive.letter == chosen[0]) {
      return drive;
    }
  }
  return *std::ranges::max_element(drives, {}, &VsDrive::free);
}

std::u16string DiskName(char letter) {
  return base::ASCIIToUTF16(std::string(1, letter)) + u":";
}

std::u16string SizeText(int64_t bytes, bool up) {
  bytes = std::max<int64_t>(bytes, 0);
  if (bytes < kMB) {
    return L("%@ KB", base::NumberToString16((bytes + (up ? 1023 : 0)) / 1024));
  }
  if (bytes < 1024 * kMB) {
    return L("%@ MB", base::NumberToString16((bytes + (up ? kMB - 1 : 0)) / kMB));
  }
  icu::UnicodeString text;
  UErrorCode error = U_ZERO_ERROR;
  std::unique_ptr<icu::NumberFormat> format(
      icu::NumberFormat::createInstance(icu::Locale(CurrentLanguage().c_str()), error));
  const double gigabytes = static_cast<double>(bytes / (100 * kMB)) * 100 / 1024;
  if (U_FAILURE(error) || !format) {
    return L("%@ GB", base::NumberToString16(static_cast<int>(gigabytes)));
  }
  format->setMaximumFractionDigits(1);
  format->format(gigabytes, text);
  return L("%@ GB", std::u16string(text.getBuffer(), static_cast<size_t>(text.length())));
}

std::u16string ShownPath(const base::FilePath& path) {
  std::string text = path.value();
  if (text.size() > 2 && text[0] == '/' && base::IsAsciiAlpha(text[1]) && text[2] == '/') {
    text = base::StrCat({std::string(1, base::ToUpperASCII(text[1])), ":", text.substr(2)});
    std::ranges::replace(text, '/', '\\');
  }
  return base::UTF8ToUTF16(text);
}

std::string NameForDisk(const std::string& name) {
  std::u16string text;
  for (char16_t c : base::UTF8ToUTF16(name)) {
    const bool not_there = c < 32 || (c < 128 && std::string_view("\\/:*?\"<>|").contains(static_cast<char>(c)));
    text += not_there ? u'_' : c;
  }
  // (A path has 256 letters there, with its folders and ".part". The end stays: it
  // says what kind of file it is.)
  constexpr size_t kMost = 120;
  if (text.size() > kMost) {
    const size_t dot = text.rfind(u'.');
    const std::u16string end = dot != std::u16string::npos && text.size() - dot <= 12 ? text.substr(dot) : std::u16string();
    text = text.substr(0, kMost - end.size()) + end;
  }
  base::TrimString(text, u" .", &text);
  return text.empty() ? "download" : base::UTF16ToUTF8(text);
}

long OpenWithPhone(const base::FilePath& path) {
  const std::string& name = path.value();
  const long error = vs_syscall(VS_APP_open, reinterpret_cast<long>(name.data()), static_cast<long>(name.size()), 0, 0, 0, 0);
  LOG(WARNING) << "vs: the phone opens " << name << ": " << error;
  return error;
}

base::FilePath CacheFolder(const base::FilePath& profile) {
  static const base::NoDestructor<base::FilePath> folder([&profile] {
    const std::string chosen = Store::Get().Kept("cache-disk");
    base::FilePath at = profile;
    std::vector<base::FilePath> others;
    for (const VsDrive& drive : Drives()) {
      const base::FilePath there = base::FilePath(UNSAFE_TODO(drive.folder)).Append("Cache");
      if (chosen.size() == 1 && drive.letter == chosen[0] && drive.letter != 'C') {
        at = there;
      } else {
        others.push_back(there);
      }
    }
    if (at != profile) {
      others.push_back(profile);
    }
    LOG(WARNING) << "vs: the caches are in " << at << (chosen.empty() || at != profile ? "" : ": the disk chosen is not there");
    // (|profile| has other things, too: only the caches' own folders. A phone that
    // gave its disk to a PC for a while keeps what is there.)
    base::ThreadPool::PostTask(
        FROM_HERE, {base::MayBlock(), base::TaskPriority::BEST_EFFORT, base::TaskShutdownBehavior::SKIP_ON_SHUTDOWN},
        base::BindOnce(
            [](std::vector<base::FilePath> folders) {
              for (const base::FilePath& folder : folders) {
                for (const char* name : {"Cache", "Code Cache"}) {
                  const base::FilePath old = folder.Append(name);
                  if (base::PathExists(old)) {
                    LOG(WARNING) << "vs: an old cache goes: " << old << ", " << base::DeletePathRecursively(old);
                  }
                }
              }
            },
            std::move(others)));
    return at;
  }());
  return *folder;
}

}  // namespace venetium
