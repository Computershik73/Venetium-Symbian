// Copyright 2026 The Venetium-symbian Authors. GPL-3.0 (see LICENSE).
//
// A file of the phone's for a page: its disks, and their folders one from another.

#include <algorithm>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "base/files/file_enumerator.h"
#include "base/files/file_util.h"
#include "base/functional/bind.h"
#include "base/i18n/case_conversion.h"
#include "base/logging.h"
#include "base/memory/weak_ptr.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/thread_pool.h"
#include "content/public/browser/file_select_listener.h"
#include "net/base/mime_util.h"
#include "third_party/blink/public/mojom/choosers/file_chooser.mojom.h"
#include "venetium_symbian/shell/vs_browser.h"
#include "venetium_symbian/shell/vs_disks.h"
#include "venetium_symbian/shell/vs_downloads.h"
#include "venetium_symbian/shell/vs_sheet.h"
#include "venetium_symbian/shell/vs_store.h"
#include "venetium_symbian/shell/vs_strings.h"

namespace venetium {

namespace {

using Mode = blink::mojom::FileChooserParams::Mode;
constexpr size_t kMostRows = 400;

// What the page asked, for as long as its answer is not there. Without one, when the
// lists are closed, the page is told that nothing was chosen.
struct Wish {
  ~Wish() {
    if (listener) {
      listener->FileSelectionCanceled();
    }
  }
  void Take(std::vector<base::FilePath> paths) {
    std::vector<blink::mojom::FileChooserFileInfoPtr> files;
    for (const base::FilePath& path : paths) {
      files.push_back(blink::mojom::FileChooserFileInfo::NewNativeFile(
          blink::mojom::NativeFileInfo::New(path, std::u16string(), std::vector<std::u16string>())));
    }
    LOG(WARNING) << "vs: files for a page: " << files.size();
    std::exchange(listener, nullptr)->FileSelected(std::move(files), base::FilePath(), mode);
  }
  // (|accept|: "image/*", "text/plain", ".mp3".)
  bool Wants(const base::FilePath& path) const {
    if (accept.empty()) {
      return true;
    }
    std::string type;
    net::GetMimeTypeFromFile(path, &type);
    return std::ranges::any_of(accept, [&](const std::string& one) {
      return one.starts_with(".") ? base::EndsWith(path.value(), one, base::CompareCase::INSENSITIVE_ASCII)
                                  : !type.empty() && net::MatchesMimeType(one, type);
    });
  }

  scoped_refptr<content::FileSelectListener> listener;
  Mode mode = Mode::kOpen;
  std::vector<std::string> accept;
  std::vector<base::FilePath> chosen;
};

struct Entry {
  base::FilePath path;
  std::u16string name, order;
  bool folder = false;
  int64_t size = 0;
};

std::vector<Entry> Read(const base::FilePath& folder) {
  std::vector<Entry> entries;
  base::FileEnumerator all(folder, false, base::FileEnumerator::FILES | base::FileEnumerator::DIRECTORIES);
  for (base::FilePath path = all.Next(); !path.empty() && entries.size() < 5000; path = all.Next()) {
    const base::FileEnumerator::FileInfo info = all.GetInfo();
    Entry entry;
    entry.path = path;
    entry.name = base::UTF8ToUTF16(path.BaseName().value());
    entry.order = base::i18n::ToLower(entry.name);
    entry.folder = info.IsDirectory();
    entry.size = info.GetSize();
    entries.push_back(std::move(entry));
  }
  return entries;
}

class FolderPage : public GroupList {
 public:
  FolderPage(Sheet* sheet, std::shared_ptr<Wish> wish) : sheet_(sheet), wish_(std::move(wish)) {}
  void set_sheet(Sheet* sheet) { sheet_ = sheet; }

  // The disks, and the folder something was taken from last.
  void ShowDisks() {
    Fill([this](GroupList& list) {
      const base::FilePath last(Store::Get().Kept("picked-from"));
      if (!last.empty() && base::DirectoryExists(last)) {
        list.Header(std::u16string());
        AddFolder(list, ShownPath(last), std::u16string(), last);
      }
      list.Header(std::u16string());
      for (const VsDrive& drive : Drives()) {
        // (Of C: only what is the user's: the rest cannot be read.)
        const base::FilePath downloads(UNSAFE_TODO(drive.downloads));
        AddFolder(list, DiskName(drive.letter), std::u16string(), downloads.DirName());
      }
    });
  }

  void ShowFolder(const base::FilePath& folder) {
    folder_ = folder;
    ShowDone();
    Fill([](GroupList& list) {});
    base::ThreadPool::PostTaskAndReplyWithResult(
        FROM_HERE, {base::MayBlock(), base::TaskPriority::USER_BLOCKING}, base::BindOnce(&Read, folder),
        base::BindOnce(&FolderPage::Has, weak_.GetWeakPtr()));
  }

 private:
  void Has(std::vector<Entry> entries) {
    // Folders, then what the page can use, then what it did not ask for, paler.
    for (Entry& entry : entries) {
      rows_.emplace_back(entry.folder ? 0 : wish_->Wants(entry.path) ? 1 : 2, std::move(entry));
    }
    std::ranges::sort(rows_, [](const auto& a, const auto& b) {
      return a.first != b.first ? a.first < b.first : a.second.order < b.second.order;
    });
    if (rows_.size() > kMostRows) {
      rows_.resize(kMostRows);
    }
    Fill([this](GroupList& list) {
      list.Header(std::u16string());
      for (const auto& [kind, entry] : rows_) {
        if (kind == 0) {
          AddFolder(list, entry.name, std::u16string(), entry.path);
          continue;
        }
        Item item;
        item.title = entry.name;
        item.detail = SizeText(entry.size, true);
        item.dim = kind == 2;
        const base::FilePath path = entry.path;
        if (wish_->mode == Mode::kOpenMultiple) {
          item.kind = Item::kCheck;
          item.on = std::ranges::contains(wish_->chosen, path);
          item.tap = [this, path] {
            if (std::erase(wish_->chosen, path) == 0) {
              wish_->chosen.push_back(path);
            }
            ShowDone();
            Refill();
          };
        } else {
          item.tap = [this, path] { Take({path}); };
        }
        list.Add(item);
      }
      if (rows_.empty()) {
        list.Footer(L("No files here"));
      }
    });
  }

  void ShowDone() {
    if (wish_->mode == Mode::kOpenMultiple) {
      sheet_->SetRight(L("Done"), [this] { Take(wish_->chosen); }, true);
      sheet_->EnableRight(!wish_->chosen.empty());
    }
  }

  void Take(std::vector<base::FilePath> paths) {
    if (paths.empty() || !wish_->listener) {
      return;
    }
    Store::Get().KeepNote("picked-from", paths.back().DirName().value());
    std::shared_ptr<Wish> wish = wish_;
    sheet_->Close();
    wish->Take(std::move(paths));
  }

  void AddFolder(GroupList& list, const std::u16string& name, const std::u16string& detail, const base::FilePath& folder) {
    Item item;
    item.kind = Item::kOpens;
    item.title = name;
    item.detail = detail;
    item.tap = [this, name, folder] {
      auto page = std::make_unique<FolderPage>(sheet_, wish_);
      FolderPage* raw = page.get();
      sheet_->Push(name.substr(name.rfind(u'\\') == std::u16string::npos ? 0 : name.rfind(u'\\') + 1), std::move(page));
      raw->ShowFolder(folder);
    };
    list.Add(item);
  }

  raw_ptr<Sheet> sheet_;
  std::shared_ptr<Wish> wish_;
  base::FilePath folder_;
  std::vector<std::pair<int, Entry>> rows_;
  base::WeakPtrFactory<FolderPage> weak_{this};
};

}  // namespace

void PickFiles(scoped_refptr<content::FileSelectListener> listener, const blink::mojom::FileChooserParams& params) {
  // (Whole folders, and files to be written by a page: not here.)
  if (params.mode != Mode::kOpen && params.mode != Mode::kOpenMultiple) {
    listener->FileSelectionCanceled();
    return;
  }
  auto wish = std::make_shared<Wish>();
  wish->listener = std::move(listener);
  wish->mode = params.mode;
  for (const std::u16string& one : params.accept_types) {
    wish->accept.push_back(base::ToLowerASCII(base::UTF16ToUTF8(one)));
  }
  Browser::Get().CancelEditing();
  auto page = std::make_unique<FolderPage>(nullptr, std::move(wish));
  FolderPage* raw = page.get();
  raw->set_sheet(Sheet::Open(L("Choose a file"), std::move(page), L("Cancel")));
  raw->ShowDisks();
}

}  // namespace venetium
