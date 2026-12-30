// Copyright 2026 The Venetium-symbian Authors. GPL-3.0 (see LICENSE).

#include "venetium_symbian/shell/vs_downloads.h"

#include <algorithm>
#include <utility>

#include "base/files/file_util.h"
#include "base/functional/bind.h"
#include "base/logging.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_split.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/thread_pool.h"
#include "components/download/public/common/download_url_parameters.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/download_item_utils.h"
#include "content/public/browser/download_manager.h"
#include "content/public/browser/download_request_utils.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/referrer.h"
#include "content/shell/browser/shell.h"
#include "net/base/filename_util.h"
#include "net/traffic_annotation/network_traffic_annotation.h"
#include "venetium_symbian/shell/vs_browser.h"
#include "venetium_symbian/shell/vs_disks.h"
#include "venetium_symbian/shell/vs_sheet.h"
#include "venetium_symbian/shell/vs_store.h"
#include "venetium_symbian/shell/vs_strings.h"

namespace venetium {

namespace {

constexpr size_t kMostKept = 50;
constexpr char kPart[] = ".part";
constexpr char kDiskSetting[] = "download-disk";

using download::DownloadItem;

void Question(const std::u16string& title, const std::u16string& text, std::vector<Answer> answers) {
  venetium::Ask(title, text, std::move(answers), nullptr, /*in_colors=*/true);
}

std::u16string Percent(int64_t had, int64_t size) {
  return base::NumberToString16(size > 0 ? had * 100 / size : 0) + u"%";
}

void DeleteSoon(const base::FilePath& path) {
  base::ThreadPool::PostTask(FROM_HERE, {base::MayBlock(), base::TaskPriority::USER_VISIBLE},
                             base::BindOnce(base::IgnoreResult(&base::DeleteFile), path));
}

class Delegate : public content::DownloadManagerDelegate {
 public:
  void GetNextId(content::DownloadIdCallback callback) override {
    static uint32_t last = DownloadItem::kInvalidId;
    std::move(callback).Run(++last);
  }
  bool DetermineDownloadTarget(DownloadItem* item, download::DownloadTargetCallback* callback) override {
    Downloads::Get().Determine(item, std::move(*callback));
    return true;
  }
  void GetSaveDir(content::BrowserContext* context, base::FilePath* for_pages, base::FilePath* for_files) override {
    *for_files = *for_pages = Downloads::Get().FolderAtFirst();
  }
};

}  // namespace

content::DownloadManagerDelegate* DownloadDelegate() {
  static base::NoDestructor<Delegate> delegate;
  return delegate.get();
}

// ---- what there is -----------------------------------------------------------------------------------------------

// static
Downloads& Downloads::Get() {
  static base::NoDestructor<Downloads> downloads;
  return *downloads;
}

Downloads::Downloads() {
  Load();
}
Downloads::~Downloads() = default;

// A line each: state, time, size, path, address, name.
void Downloads::Load() {
  std::string text;
  base::ReadFileToString(base::FilePath(Store::PathOf("downloads")), &text);
  for (std::string_view line : base::SplitStringPiece(text, "\n", base::KEEP_WHITESPACE, base::SPLIT_WANT_NONEMPTY)) {
    const std::vector<std::string_view> parts = base::SplitStringPiece(line, "\t", base::KEEP_WHITESPACE, base::SPLIT_WANT_ALL);
    if (parts.size() < 6) {
      continue;
    }
    auto file = std::make_unique<File>();
    file->number = ++last_number_;
    base::StringToDouble(parts[1], &file->time);
    base::StringToInt64(parts[2], &file->size);
    file->path = base::FilePath(parts[3]);
    file->url = std::string(parts[4]);
    file->name = base::UTF8ToUTF16(parts[5]);
    file->state = parts[0] == "done" ? State::kDone : parts[0] == "stopped" ? State::kStopped : State::kFailed;
    if (parts[0] == "running") {
      // (The browser ended before it was there.)
      DeleteSoon(file->path.AddExtensionASCII("part"));
    }
    file->had = file->state == State::kDone ? file->size : 0;
    files_.push_back(std::move(file));
  }
}

void Downloads::Keep() {
  std::string text;
  size_t count = 0;
  for (const auto& file : files_) {
    if (file->state == State::kAsked || ++count > kMostKept) {
      continue;
    }
    const char* state = file->state == State::kDone      ? "done"
                        : file->state == State::kRunning ? "running"
                        : file->state == State::kStopped ? "stopped"
                                                         : "failed";
    // (A data: address may be a megabyte, and cannot be fetched again by it.)
    base::StrAppend(&text, {state, "\t", base::NumberToString(file->time), "\t", base::NumberToString(file->size), "\t",
                            file->path.value(), "\t", file->url.size() < 4000 ? file->url : "", "\t",
                            base::UTF16ToUTF8(file->name), "\n"});
  }
  const std::string path = Store::PathOf("downloads");
  base::WriteFile(base::FilePath(path), text);
}

void Downloads::Changed(bool keep) {
  if (keep) {
    Keep();
  }
  // (The list is made anew each time: twice a second is enough.)
  if (!tell_timer_.IsRunning()) {
    tell_timer_.Start(FROM_HERE, base::Milliseconds(500), base::BindOnce([](Downloads* self) { self->changed_.Notify(); },
                                                                         base::Unretained(this)));
  }
}

Downloads::File* Downloads::Find(int number) {
  for (const auto& file : files_) {
    if (file->number == number) {
      return file.get();
    }
  }
  return nullptr;
}

Downloads::File* Downloads::Find(const DownloadItem* item) {
  for (const auto& file : files_) {
    if (item && file->item == item) {
      return file.get();
    }
  }
  return nullptr;
}

bool Downloads::Running() const {
  return std::ranges::any_of(files_, [](const auto& file) { return file->state == State::kRunning; });
}

std::u16string Downloads::Line() const {
  int64_t had = 0, size = 0;
  bool running = false, known = true;
  for (const auto& file : files_) {
    if (file->state == State::kRunning) {
      running = true;
      known &= file->size > 0;
      had += file->had;
      size += file->size;
    }
  }
  return !running ? L("Downloads") : L("Downloads: %@", known ? Percent(had, size) : SizeText(had, false));
}

// ---- asking for one ----------------------------------------------------------------------------------------------------

void Downloads::Fetch(content::WebContents* contents, const GURL& url) {
  if (!contents || !url.is_valid()) {
    return;
  }
  auto parameters = content::DownloadRequestUtils::CreateDownloadForWebContentsMainFrame(contents, url, MISSING_TRAFFIC_ANNOTATION);
  const GURL page = contents->GetLastCommittedURL();
  if (page.SchemeIsHTTPOrHTTPS()) {
    const content::Referrer referrer = content::Referrer::SanitizeForRequest(url, content::Referrer(page, network::mojom::ReferrerPolicy::kDefault));
    parameters->set_referrer(referrer.url);
    parameters->set_referrer_policy(content::Referrer::ReferrerPolicyForUrlRequest(referrer.policy));
  }
  parameters->set_prompt(false);
  contents->GetBrowserContext()->GetDownloadManager()->DownloadUrl(std::move(parameters));
}

void Downloads::SavePicture(content::RenderFrameHost* frame, const GURL& url) {
  content::WebContents* contents = content::WebContents::FromRenderFrameHost(frame);
  if (contents && url.is_valid()) {
    // (As the page has it: from its cache, as a rule.)
    contents->SaveFrame(url, content::Referrer(frame->GetLastCommittedURL(), network::mojom::ReferrerPolicy::kDefault), frame);
  }
}

base::FilePath Downloads::FolderAtFirst() {
  std::optional<VsDrive> drive = DriveFor(kDiskSetting);
  const base::FilePath folder(drive ? std::string(UNSAFE_TODO(drive->downloads)) : Store::PathOf("files"));
  base::CreateDirectory(folder);
  return folder;
}

void Downloads::Determine(DownloadItem* item, download::DownloadTargetCallback callback) {
  if (!item->GetForcedFilePath().empty()) {
    download::DownloadTargetInfo info;
    info.target_path = info.intermediate_path = item->GetForcedFilePath();
    std::move(callback).Run(std::move(info));
    return;
  }
  if (File* known = Find(item)) {
    // (It broke off and goes on: where it is to go was said before.)
    download::DownloadTargetInfo info;
    info.target_path = known->path;
    info.intermediate_path = known->path.AddExtensionASCII("part");
    info.target_disposition = DownloadItem::TARGET_DISPOSITION_OVERWRITE;
    info.insecure_download_status = DownloadItem::InsecureDownloadStatus::SAFE;
    std::move(callback).Run(std::move(info));
    return;
  }
  auto file = std::make_unique<File>();
  File* raw = file.get();
  file->number = ++last_number_;
  file->item = item;
  file->url = item->GetURL().spec();
  file->time = base::Time::Now().InSecondsFSinceUnixEpoch();
  file->size = item->GetTotalBytes();
  file->had = item->GetReceivedBytes();
  const std::string name =
      NameForDisk(net::GenerateFileName(item->GetURL(), item->GetContentDisposition(), std::string(),
                                        item->GetSuggestedFilename(), item->GetMimeType(), "download").value());
  file->name = base::UTF8ToUTF16(name);
  LOG(WARNING) << "vs: a download is asked for: " << name << ", " << file->size << ", " << item->GetMimeType();
  files_.insert(files_.begin(), std::move(file));
  item->AddObserver(this);
  asked_.emplace(raw->number, std::move(callback));
  if (content::WebContents* contents = content::DownloadItemUtils::GetWebContents(item)) {
    Browser::Get().PageWasFile(contents);
  }
  Browser::Get().WhenFree([this, number = raw->number] {
    std::optional<VsDrive> drive = DriveFor(kDiskSetting);
    AskWhere(number, drive ? drive->letter : 0);
  });
}

void Downloads::AskWhere(int number, char letter) {
  File* file = Find(number);
  std::optional<VsDrive> drive = DriveOf(letter);
  if (!file || !asked_.contains(number)) {
    return;
  }
  if (!drive) {
    Refuse(number);
    Question(L("Couldn’t download the file"), file->name, {{L("Close"), {}}});
    return;
  }
  std::u16string text = file->name + u"\n";
  if (file->size > 0) {
    text += L("Size: %@", SizeText(file->size, true)) + u"\n";
  }
  text += L("To: %@", ShownPath(base::FilePath(UNSAFE_TODO(drive->downloads))));
  std::vector<Answer> answers = {{L("Cancel"), [this, number] { Refuse(number); }}};
  if (Drives().size() > 1) {
    answers.push_back({L("Another disk"), [this, number] { AskDisk(number); }});
  }
  answers.push_back({L("Download"), [this, number, letter] { Accept(number, letter); }, true});
  Question(L("Download this file?"), text, std::move(answers));
}

void Downloads::AskDisk(int number) {
  File* file = Find(number);
  if (!file) {
    return;
  }
  std::vector<Answer> answers = {{L("Cancel"), [this, number] { Refuse(number); }}};
  for (const VsDrive& drive : Drives()) {
    answers.push_back({DiskName(drive.letter) + u"  " + L("Free: %@", SizeText(drive.free, false)),
                       [this, number, letter = drive.letter] { AskWhere(number, letter); }});
  }
  Question(L("Which disk?"), file->size > 0 ? L("Needed: %@", SizeText(file->size, true)) : std::u16string(), std::move(answers));
}

void Downloads::Refuse(int number) {
  auto asked = asked_.find(number);
  if (asked == asked_.end()) {
    return;
  }
  download::DownloadTargetCallback callback = std::move(asked->second);
  asked_.erase(asked);
  if (File* file = Find(number)) {
    if (file->item) {
      file->item->RemoveObserver(this);
    }
    std::erase_if(files_, [file](const auto& one) { return one.get() == file; });
  }
  // (No place: the download is given up, and what there is of it deleted.)
  download::DownloadTargetInfo info;
  info.interrupt_reason = download::DOWNLOAD_INTERRUPT_REASON_USER_CANCELED;
  std::move(callback).Run(std::move(info));
}

void Downloads::Accept(int number, char letter) {
  File* file = Find(number);
  auto asked = asked_.find(number);
  std::optional<VsDrive> drive = DriveOf(letter);
  if (!file || asked == asked_.end() || !drive) {
    Refuse(number);
    return;
  }
  // (What is there already may be on another disk, and moves.)
  if (file->size > 0 && drive->free < file->size + kSpare) {
    std::vector<Answer> answers = {{L("Cancel"), [this, number] { Refuse(number); }}};
    if (Drives().size() > 1) {
      answers.push_back({L("Another disk"), [this, number] { AskDisk(number); }});
    }
    answers.push_back({L("Try again"), [this, number, letter] { Accept(number, letter); }, true});
    Question(L("Not enough space on disk %@", DiskName(letter)),
             L("Needed: %@", SizeText(file->size + kSpare, true)) + u"\n" + L("Free: %@", SizeText(drive->free, false)),
             std::move(answers));
    return;
  }
  Store::Get().KeepNote(kDiskSetting, std::string(1, letter));
  const base::FilePath folder(UNSAFE_TODO(drive->downloads));
  base::CreateDirectory(folder);
  // A name nothing there has, and no other download is to have.
  const base::FilePath wanted = folder.Append(base::UTF16ToUTF8(file->name));
  base::FilePath path = wanted;
  auto taken = [this, number](const base::FilePath& one) {
    return base::PathExists(one) || std::ranges::any_of(files_, [&](const auto& other) {
             return other->number != number && other->state == State::kRunning && other->path == one;
           });
  };
  for (int i = 1; i < 100 && taken(path); ++i) {
    path = wanted.InsertBeforeExtensionASCII(base::StrCat({" (", base::NumberToString(i), ")"}));
  }
  file->path = path;
  file->name = base::UTF8ToUTF16(path.BaseName().value());
  file->state = State::kRunning;
  download::DownloadTargetCallback callback = std::move(asked->second);
  asked_.erase(asked);
  Changed(true);
  download::DownloadTargetInfo info;
  info.target_path = path;
  info.intermediate_path = path.AddExtensionASCII("part");
  info.target_disposition = DownloadItem::TARGET_DISPOSITION_OVERWRITE;
  info.insecure_download_status = DownloadItem::InsecureDownloadStatus::SAFE;
  LOG(WARNING) << "vs: download: to " << path;
  std::move(callback).Run(std::move(info));
  // (A small one is there at once: nothing to tell.)
  Later(1000, [this, number] {
    if (File* file = Find(number); file && file->state == State::kRunning) {
      Browser::Get().ShowNotice(L("Downloading. The menu shows its progress"));
    }
  });
}

// ---- how it goes ---------------------------------------------------------------------------------------------------------

void Downloads::OnDownloadUpdated(DownloadItem* item) {
  File* file = Find(item);
  if (!file) {
    return;
  }
  file->had = item->GetReceivedBytes();
  file->size = std::max<int64_t>(item->GetTotalBytes(), item->GetState() == DownloadItem::COMPLETE ? file->had : 0);
  if (file->state == State::kAsked) {
    // (It broke off, or the page took it back, before one has said yes: then the
    // question's answer finds that out.)
    return;
  }
  const State before = file->state;
  switch (item->GetState()) {
    case DownloadItem::IN_PROGRESS:
      file->state = State::kRunning;
      break;
    case DownloadItem::COMPLETE:
      file->state = State::kDone;
      break;
    case DownloadItem::CANCELLED:
      file->state = State::kStopped;
      break;
    case DownloadItem::INTERRUPTED:
      file->state = State::kFailed;
      break;
    default:
      break;
  }
  if (file->state != before) {
    LOG(WARNING) << "vs: download: " << file->name << ": "
                 << (file->state == State::kDone      ? "is there"
                     : file->state == State::kRunning ? "goes on"
                     : file->state == State::kStopped ? "stopped"
                                                      : "broke off, ")
                 << (file->state == State::kFailed ? download::DownloadInterruptReasonToString(item->GetLastReason()) : "")
                 << ", " << file->had << " of " << file->size;
    if (file->state == State::kDone || file->state == State::kFailed) {
      Browser::Get().WhenFree([this, number = file->number] {
        // (Unless it was looked at in the list, or goes on by itself again.)
        File* file = Find(number);
        if (file && (file->state == State::kDone || file->state == State::kFailed)) {
          Ask(number);
        }
      });
    }
  }
  Changed(file->state != before);
}

void Downloads::OnDownloadDestroyed(DownloadItem* item) {
  if (File* file = Find(item)) {
    file->item = nullptr;
    asked_.erase(file->number);
    if (file->state == State::kAsked) {
      std::erase_if(files_, [file](const auto& one) { return one.get() == file; });
    } else if (file->state == State::kRunning) {
      file->state = State::kFailed;
    }
  }
}

void Downloads::Ask(int number) {
  File* file = Find(number);
  if (!file) {
    return;
  }
  std::vector<Answer> answers = {{L("Close"), {}}};
  std::u16string title, text = file->name;
  switch (file->state) {
    case State::kAsked:
      return;
    case State::kRunning:
      title = file->size > 0 ? L("Downloading: %@", Percent(file->had, file->size)) : L("Downloading: %@", SizeText(file->had, false));
      answers.push_back({L("Stop the download"), [this, number] {
                           File* file = Find(number);
                           if (file && file->item && file->state == State::kRunning) {
                             file->item->Cancel(/*user_cancel=*/true);
                           }
                         }});
      break;
    case State::kDone:
      title = L("The file is downloaded");
      text += u"\n" + SizeText(file->size, true) + u"\n" + ShownPath(file->path.DirName());
      answers.push_back({L("Delete the file"), [this, number] {
                           if (File* file = Find(number)) {
                             DeleteSoon(file->path);
                             Forget(number);
                           }
                         }});
      answers.push_back({L("Open"), [this, number] { Open(number); }, true});
      break;
    case State::kFailed:
    case State::kStopped:
      title = file->state == State::kFailed ? L("Couldn’t download the file") : L("The download was stopped");
      if (file->item ? file->item->CanResume() || !file->url.empty() : !file->url.empty()) {
        answers.push_back({L("Try again"), [this, number] { Again(number); }, true});
      }
      break;
  }
  Question(title, text, std::move(answers));
}

void Downloads::Open(int number) {
  File* file = Find(number);
  if (!file) {
    return;
  }
  if (!base::PathExists(file->path)) {
    Browser::Get().ShowNotice(L("The file is not there any more"));
    return;
  }
  if (OpenWithPhone(file->path)) {
    Question(L("The phone has no program for this file"), ShownPath(file->path), {{L("Close"), {}}});
  }
}

void Downloads::Again(int number) {
  File* file = Find(number);
  if (!file) {
    return;
  }
  if (file->item && file->item->CanResume()) {
    file->item->Resume(/*user_resume=*/true);
    return;
  }
  const GURL url(file->url);
  const Tab* tab = Browser::Get().selected();
  Forget(number);
  if (tab && tab->shell) {
    // (With the page's own cookies.)
    Fetch(tab->shell->web_contents(), url);
  } else {
    Browser::Get().NavigateToUrl(url);
  }
}

// Out of the list. The file, if it is there, stays.
void Downloads::Forget(int number) {
  File* file = Find(number);
  if (!file || file->state == State::kRunning || file->state == State::kAsked) {
    return;
  }
  if (file->item) {
    file->item->RemoveObserver(this);
    if (file->state != State::kDone) {
      file->item->Remove();
    }
  }
  std::erase_if(files_, [file](const auto& one) { return one.get() == file; });
  Changed(true);
}

void Downloads::ForgetDone() {
  std::vector<int> numbers;
  for (const auto& file : files_) {
    numbers.push_back(file->number);
  }
  for (int number : numbers) {
    Forget(number);
  }
}

// ---- the list --------------------------------------------------------------------------------------------------------------

namespace {

class DownloadList : public GroupList {
 public:
  void Start(Sheet* sheet) {
    sheet_ = sheet;
    sheet->SetRight(L("Clear"), [this] {
      Downloads::Get().ForgetDone();
      Refill();
    });
    Fill([this](GroupList& list) { FillAll(list); });
    changed_ = Downloads::Get().Listen(base::BindRepeating(&DownloadList::Refill, base::Unretained(this)));
  }

 private:
  void FillAll(GroupList& list) {
    using State = Downloads::State;
    list.Header(std::u16string());
    bool any = false, any_done = false;
    for (const auto& file : Downloads::Get().files()) {
      if (file->state == State::kAsked) {
        continue;
      }
      any = true;
      any_done |= file->state != State::kRunning;
      Item item;
      item.kind = Item::kOpens;
      item.title = file->name;
      switch (file->state) {
        case State::kRunning:
          item.below = file->size > 0 ? Percent(file->had, file->size) + u" · " + SizeText(file->size, true) : SizeText(file->had, false);
          break;
        case State::kDone:
          item.below = SizeText(file->size, true) + u" · " + ShownPath(file->path.DirName());
          break;
        case State::kFailed:
          item.below = L("Couldn’t download the file");
          break;
        default:
          item.below = L("The download was stopped");
      }
      const int number = file->number;
      item.tap = [number] { Downloads::Get().Ask(number); };
      if (file->state != State::kRunning) {
        item.erase = [this, number] {
          Downloads::Get().Forget(number);
          Refill();
        };
      }
      list.Add(item);
    }
    std::optional<VsDrive> drive = DriveFor(kDiskSetting);
    const std::u16string where = drive ? L("To: %@", ShownPath(base::FilePath(UNSAFE_TODO(drive->downloads)))) : std::u16string();
    list.Footer(any ? where : L("No downloads yet"));
    sheet_->EnableRight(any_done);
  }

  raw_ptr<Sheet> sheet_ = nullptr;
  base::CallbackListSubscription changed_;
};

}  // namespace

void OpenDownloads() {
  auto list = std::make_unique<DownloadList>();
  DownloadList* raw = list.get();
  raw->Start(Sheet::Open(L("Downloads"), std::move(list), L("Done")));
}

}  // namespace venetium
