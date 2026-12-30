// Copyright 2026 The Venetium-symbian Authors. GPL-3.0 (see LICENSE).

#include "venetium_symbian/shell/vs_update.h"

#include <algorithm>
#include <array>
#include <utility>

#include "base/command_line.h"
#include "base/compiler_specific.h"
#include "base/files/file_util.h"
#include "base/functional/bind.h"
#include "base/json/json_reader.h"
#include "base/logging.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/thread_pool.h"
#include "base/time/time.h"
#include "base/values.h"
#include "base/version.h"
#include "base/version_info/version_info.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/storage_partition.h"
#include "crypto/hash.h"
#include "net/base/load_flags.h"
#include "net/base/net_errors.h"
#include "net/base/url_util.h"
#include "net/http/http_response_headers.h"
#include "net/traffic_annotation/network_traffic_annotation.h"
#include "net/url_request/redirect_info.h"
#include "services/network/public/cpp/resource_request.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"
#include "services/network/public/cpp/simple_url_loader.h"
#include "services/network/public/mojom/url_response_head.mojom.h"
#include "third_party/icu/source/i18n/unicode/numfmt.h"
#include "url/gurl.h"
#include "venetium_symbian/shell/vs_browser.h"
#include "venetium_symbian/shell/vs_store.h"
#include "venetium_symbian/shell/vs_strings.h"
#include "venetium_symbian/shell/vs_ui.h"

extern "C" long vs_syscall(long n, long a, long b, long c, long d, long e, long f);

namespace venetium {

namespace {

constexpr char kLatest[] = "https://api.github.com/repos/Computershik73/Venetium-Symbian/releases/latest";
constexpr int64_t kMB = 1024 * 1024;
// What the phone's installer wants besides, and what is to be left of any disk.
constexpr int64_t kSpareToInstall = 8 * kMB, kSpare = 2 * kMB;
constexpr int64_t kLargest = 400 * kMB;
constexpr int kTries = 6;

std::u16string Wide(const std::string& text) {
  return base::UTF8ToUTF16(text);
}

// As the phone's file manager counts: a megabyte has 1024 KB. |up|: what is needed
// is never told as less than it is, what is free never as more.
std::u16string SizeText(int64_t bytes, bool up) {
  bytes = std::max<int64_t>(bytes, 0);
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

std::u16string DiskName(char letter) {
  return base::ASCIIToUTF16(std::string(1, letter)) + u":";
}

void AskUser(const std::u16string& title, const std::u16string& text, std::vector<Answer> answers) {
  Ask(title, text, std::move(answers), nullptr, /*in_colors=*/true);
}

// Another place to look at, for trying it all out.
GURL ReleaseUrl() {
  const std::string other = base::CommandLine::ForCurrentProcess()->GetSwitchValueASCII("vs-update-url");
  return GURL(other.empty() ? kLatest : other);
}

bool MayFetchFrom(const GURL& url) {
  return url.SchemeIs(url::kHttpsScheme) || (url.SchemeIs(url::kHttpScheme) && net::IsLocalhost(url));
}

std::unique_ptr<network::ResourceRequest> RequestFor(const GURL& url) {
  auto request = std::make_unique<network::ResourceRequest>();
  request->url = url;
  request->credentials_mode = network::mojom::CredentialsMode::kOmit;
  request->load_flags = net::LOAD_DISABLE_CACHE | net::LOAD_BYPASS_CACHE;
  // (GitHub answers nobody who does not say who he is.)
  request->headers.SetHeader("User-Agent", base::StrCat({"Venetium-Symbian/", OwnVersion()}));
  return request;
}

network::mojom::URLLoaderFactory* Factory() {
  content::BrowserContext* context = Browser::Get().context();
  return context ? context->GetDefaultStoragePartition()->GetURLLoaderFactoryForBrowserProcess().get() : nullptr;
}

}  // namespace

const std::string& OwnVersion() {
  static const base::NoDestructor<std::string> version([] {
    const std::string given = base::CommandLine::ForCurrentProcess()->GetSwitchValueASCII("vs-version");
    if (base::Version(given).IsValid()) {
      return given;
    }
    // (An engine by itself, on a PC: before the first package.)
    const base::Version chromium(version_info::GetVersionNumber());
    const auto& part = chromium.components();
    return base::StrCat({base::NumberToString(part[0]), ".", base::NumberToString(part[2]), ".",
                         base::NumberToString(part[3]), ".0"});
  }());
  return *version;
}

// ---- the package's file, on a thread that may wait for the disk ------------------------------------------------

class Updater::Package {
 public:
  // -> how much of it is there.
  int64_t Open(const base::FilePath& path) {
    if (!base::CreateDirectory(path.DirName())) {
      return -1;
    }
    file_.Initialize(path, base::File::FLAG_OPEN_ALWAYS | base::File::FLAG_WRITE | base::File::FLAG_READ);
    at_ = file_.IsValid() ? file_.GetLength() : -1;
    return at_;
  }
  void BeginAgain() {
    file_.SetLength(0);
    at_ = 0;
  }
  bool Write(std::string data) {
    if (!file_.IsValid() || !file_.WriteAndCheck(at_, base::as_byte_span(data))) {
      return false;
    }
    at_ += static_cast<int64_t>(data.size());
    return true;
  }
  void Close() { file_.Close(); }

  enum Result { kRight, kWrong, kNotRead };
  // The right one gets its name.
  Result Compare(const base::FilePath& path, const base::FilePath& whole, const std::string& sha256) {
    file_.Close();
    const bool named = base::PathExists(whole);
    {
      base::File file(named ? whole : path, base::File::FLAG_OPEN | base::File::FLAG_READ);
      std::array<uint8_t, crypto::hash::kSha256Size> digest;
      if (!file.IsValid() || !crypto::hash::HashFile(crypto::hash::kSha256, &file, digest)) {
        return kNotRead;
      }
      if (base::ToLowerASCII(base::HexEncode(digest)) != sha256) {
        file.Close();
        base::DeleteFile(named ? whole : path);
        return kWrong;
      }
    }
    return named || base::Move(path, whole) ? kRight : kNotRead;
  }
  void Delete(const base::FilePath& path) {
    file_.Close();
    base::DeleteFile(path);
  }

 private:
  base::File file_;
  int64_t at_ = 0;
};

// ---- what is known --------------------------------------------------------------------------------------------------

Updater& Updater::Get() {
  static base::NoDestructor<Updater> updater;
  return *updater;
}

Updater::Updater() = default;
Updater::~Updater() = default;

void Updater::Start() {
  package_ = base::SequenceBound<Package>(base::ThreadPool::CreateSequencedTaskRunner(
      {base::MayBlock(), base::TaskPriority::USER_VISIBLE, base::TaskShutdownBehavior::SKIP_ON_SHUTDOWN}));
  Load();
  if (release_ && base::Version(release_->version) <= base::Version(OwnVersion())) {
    LOG(WARNING) << "vs: this is " << OwnVersion() << ": the package is not needed any more";
    Forget();
  }
  if (release_) {
    // (Once what was open is there again.)
    again_.Start(FROM_HERE, base::Milliseconds(2500), base::BindOnce(
        [](Updater* self) { self->WhenFree([self] { self->Offer(); }); }, base::Unretained(this)));
  }
  CheckLater();
}

void Updater::CheckLater() {
  double last = 0;
  base::StringToDouble(Store::Get().Kept("update-checked"), &last);
  const base::TimeDelta since = base::Time::Now() - base::Time::FromSecondsSinceUnixEpoch(last);
  // (A clock that was put back would keep it from ever looking.)
  const bool due = last <= 0 || since.is_negative() || since >= base::Days(1);
  day_.Start(FROM_HERE, due ? base::Seconds(10) : std::max<base::TimeDelta>(base::Seconds(10), base::Days(1) - since),
             base::BindOnce(&Updater::Check, base::Unretained(this), false));
}

void Updater::Load() {
  Store& store = Store::Get();
  Release release;
  release.version = store.Kept("update-version");
  release.url = store.Kept("update-url");
  release.sha256 = store.Kept("update-sha256");
  if (!base::Version(release.version).IsValid() || !base::StringToInt64(store.Kept("update-size"), &release.size) ||
      !base::StringToInt64(store.Kept("update-installed"), &release.installed)) {
    return;
  }
  const std::string disk = store.Kept("update-disk");
  if (disk.size() == 1) {
    if (std::optional<VsDrive> drive = DriveOf(disk[0])) {
      disk_ = drive->letter;
      folder_ = UNSAFE_TODO(drive->folder);
    }
  }
  release_ = std::move(release);
}

void Updater::Keep() {
  Store& store = Store::Get();
  store.KeepNote("update-version", release_ ? release_->version : "");
  store.KeepNote("update-url", release_ ? release_->url : "");
  store.KeepNote("update-sha256", release_ ? release_->sha256 : "");
  store.KeepNote("update-size", release_ ? base::NumberToString(release_->size) : "");
  store.KeepNote("update-installed", release_ ? base::NumberToString(release_->installed) : "");
  store.KeepNote("update-disk", release_ && disk_ ? std::string(1, disk_) : "");
}

// The package goes too.
void Updater::Forget() {
  if (release_ && disk_) {
    package_.AsyncCall(&Package::Delete).WithArgs(Path(false));
    package_.AsyncCall(&Package::Delete).WithArgs(Path(true));
  }
  release_.reset();
  disk_ = 0;
  folder_.clear();
  had_ = 0;
  compared_ = false;
  Keep();
}

void Updater::Changed() {
  changed_.Notify();
}

base::FilePath Updater::Path(bool whole) const {
  return base::FilePath(folder_).Append(base::StrCat({"Venetium_", release_->version, whole ? ".sis" : ".part"}));
}

// As the phone's file manager has it.
std::u16string Updater::ShownPath() const {
  return DiskName(disk_) + u"\\Venetium\\" + Wide(Path(true).BaseName().value());
}

std::u16string Updater::Line() const {
  if (state_ == State::kChecking) {
    return L("Looking for updates…");
  }
  if (!release_) {
    return std::u16string();
  }
  switch (state_) {
    case State::kFetching:
      return L("Downloading the update: %@", base::NumberToString16(std::max(percent_, 0)) + u"%");
    case State::kComparing:
      return L("Checking the package…");
    default:
      return compared_ ? L("The update is ready") : L("Venetium %@ is available", Wide(release_->version));
  }
}

void Updater::GoOn() {
  switch (state_) {
    case State::kChecking:
    case State::kComparing:
      return;
    case State::kFetching:
      AskUser(Line(), std::u16string(), {{L("Close"), {}}, {L("Stop the download"), [this] {
                                                          if (state_ == State::kFetching) {
                                                            LOG(WARNING) << "vs: update: stopped at " << had_;
                                                            Interrupted("stopped", true);
                                                          }
                                                        }}});
      return;
    case State::kIdle:
      if (!release_) {
        Check(true);
      } else if (compared_) {
        OfferInstall();
      } else {
        Offer();
      }
  }
}

void Updater::WhenFree(std::function<void()> action) {
  when_free_ = std::move(action);
  TryNow();
}

void Updater::TryNow() {
  if (!when_free_) {
    return;
  }
  Browser& browser = Browser::Get();
  const bool covered = std::ranges::any_of(Root::Get().window()->children(),
                                           [](const auto& view) { return view->AsOverlay() != nullptr; });
  if (covered || browser.editing() || Root::Get().field() || !browser.visible()) {
    free_timer_.Start(FROM_HERE, base::Seconds(2), base::BindOnce(&Updater::TryNow, base::Unretained(this)));
    return;
  }
  std::exchange(when_free_, nullptr)();
}

// ---- looking ---------------------------------------------------------------------------------------------------------

void Updater::Check(bool asked) {
  network::mojom::URLLoaderFactory* factory = Factory();
  if (state_ != State::kIdle || !factory) {
    if (!asked) {
      day_.Start(FROM_HERE, base::Minutes(10), base::BindOnce(&Updater::Check, base::Unretained(this), false));
    }
    return;
  }
  const GURL url = ReleaseUrl();
  if (!url.is_valid() || !MayFetchFrom(url)) {
    return;
  }
  state_ = State::kChecking;
  Changed();
  auto request = RequestFor(url);
  request->headers.SetHeader("Accept", "application/vnd.github+json");
  check_ = network::SimpleURLLoader::Create(std::move(request), MISSING_TRAFFIC_ANNOTATION);
  check_->SetTimeoutDuration(base::Seconds(60));
  check_->DownloadToString(factory, base::BindOnce(&Updater::Checked, base::Unretained(this), asked), 512 * 1024);
}

// The answer of releases/latest. Nothing in it is taken as it is.
std::optional<Updater::Release> Updater::Read(const std::string& json) {
  std::optional<base::DictValue> dict = base::JSONReader::ReadDict(json, base::JSON_PARSE_RFC);
  const std::string* tag = dict ? dict->FindString("tag_name") : nullptr;
  const base::ListValue* assets = dict ? dict->FindList("assets") : nullptr;
  if (!tag || !assets) {
    return std::nullopt;
  }
  const base::Version version(base::StartsWith(*tag, "v") ? tag->substr(1) : *tag);
  if (!version.IsValid()) {
    return std::nullopt;
  }
  for (const base::Value& value : *assets) {
    const base::DictValue* asset = value.GetIfDict();
    const std::string* name = asset ? asset->FindString("name") : nullptr;
    const std::string* address = asset ? asset->FindString("browser_download_url") : nullptr;
    const std::string* digest = asset ? asset->FindString("digest") : nullptr;
    if (!name || *name != base::StrCat({"Venetium_", version.GetString(), ".sis"}) || !address || !digest) {
      continue;
    }
    Release release;
    release.version = version.GetString();
    const GURL url(*address);
    release.url = url.spec();
    release.size = static_cast<int64_t>(asset->FindDouble("size").value_or(0));
    constexpr std::string_view kSha256 = "sha256:";
    if (!base::StartsWith(*digest, kSha256) || digest->size() != kSha256.size() + 64) {
      continue;
    }
    release.sha256 = base::ToLowerASCII(digest->substr(kSha256.size()));
    if (!std::ranges::all_of(release.sha256, [](char c) { return base::IsHexDigit(c); }) || !url.is_valid() ||
        !MayFetchFrom(url) || release.size <= 0 || release.size > kLargest) {
      continue;
    }
    // (The release's text says what it takes when it is unpacked. Without that: what
    // the packages so far would have.)
    release.installed = release.size + release.size / 4;
    constexpr std::string_view kInstalled = "installed-bytes: ";
    if (const std::string* body = dict->FindString("body")) {
      const size_t at = body->find(kInstalled);
      if (at != std::string::npos) {
        size_t end = at + kInstalled.size();
        while (end < body->size() && base::IsAsciiDigit((*body)[end])) {
          ++end;
        }
        int64_t installed = 0;
        if (base::StringToInt64(body->substr(at + kInstalled.size(), end - at - kInstalled.size()), &installed) &&
            installed > 0 && installed <= kLargest) {
          release.installed = installed;
        }
      }
    }
    return release;
  }
  return std::nullopt;
}

void Updater::Checked(bool asked, std::optional<std::string> json) {
  const int error = check_->NetError();
  check_.reset();
  state_ = State::kIdle;
  std::optional<Release> found = json ? Read(*json) : std::nullopt;
  if (!found) {
    LOG(WARNING) << "vs: update: " << (json ? "no release with a package" : net::ErrorToString(error));
    // (Without a network at the start of a day, not only on the next one.)
    day_.Start(FROM_HERE, base::Hours(1), base::BindOnce(&Updater::Check, base::Unretained(this), false));
    Changed();
    if (asked) {
      Browser::Get().ShowNotice(L("Couldn’t look for updates"));
    }
    return;
  }
  Store::Get().KeepNote("update-checked", base::NumberToString(base::Time::Now().InSecondsFSinceUnixEpoch()));
  CheckLater();
  LOG(WARNING) << "vs: update: the last one is " << found->version << ", this is " << OwnVersion();
  if (base::Version(found->version) <= base::Version(OwnVersion())) {
    if (release_) {
      Forget();
    }
    Changed();
    if (asked) {
      Browser::Get().ShowNotice(L("You have the newest version"));
    }
    return;
  }
  const bool known = release_ && release_->version == found->version && release_->sha256 == found->sha256;
  if (!known) {
    if (release_) {
      Forget();
    }
    release_ = std::move(found);
    Keep();
  }
  Changed();
  if (asked) {
    GoOn();
  } else if (!known) {
    again_.Stop();
    WhenFree([this] { Offer(); });
  }
}

// ---- the questions --------------------------------------------------------------------------------------------------------

void Updater::Offer() {
  if (!release_ || state_ != State::kIdle) {
    return;
  }
  LOG(WARNING) << "vs: update: offered, " << release_->version;
  // (What was begun goes on where it is, unless one wants it elsewhere.)
  const bool begun = disk_ && DriveOf(disk_);
  std::vector<Answer> answers = {{L("Later"), {}}};
  if (begun) {
    answers.push_back({L("Another disk"), [this] { ChooseDisk(); }});
  }
  answers.push_back({L("Update"), [this, begun] { begun ? Chosen(disk_) : ChooseDisk(); }, true});
  AskUser(L("Venetium %@ is available", Wide(release_->version)),
      L("You have version %@.", Wide(OwnVersion())) + u"\n" + L("Size: %@", SizeText(release_->size, true)), std::move(answers));
}

// For the rest of the package; on C: for what it installs, too.
int64_t Updater::NeededForPackage(char letter) const {
  const int64_t rest = release_->size - (letter == disk_ ? had_ : 0);
  return std::max<int64_t>(rest, 0) + (letter == 'C' ? release_->installed + kSpareToInstall : kSpare);
}

void Updater::ChooseDisk() {
  if (!release_ || state_ != State::kIdle) {
    return;
  }
  std::vector<VsDrive> drives = Drives();
  if (drives.size() == 1) {
    Chosen(drives[0].letter);
    return;
  }
  // Those with room for it first, the emptiest of them before the others.
  auto fits = [this](const VsDrive& drive) { return drive.free >= NeededForPackage(drive.letter); };
  std::ranges::stable_sort(drives, [&](const VsDrive& a, const VsDrive& b) {
    return fits(a) != fits(b) ? fits(a) : a.free > b.free;
  });
  std::vector<Answer> answers = {{L("Cancel"), {}}};
  for (const VsDrive& drive : drives) {
    const char letter = drive.letter;
    answers.push_back({DiskName(letter) + u"  " + L("Free: %@", SizeText(drive.free, false)),
                       [this, letter] { Chosen(letter); }, answers.size() == 1 && fits(drive)});
  }
  AskUser(L("Which disk to download the update to?"),
      L("Needed: %@", SizeText(release_->size + kSpare, true)) + u"\n" +
          L("Venetium itself is always installed on disk C:. Needed there: %@",
            SizeText(release_->installed + kSpareToInstall, true)),
      std::move(answers));
}

void Updater::Chosen(char letter) {
  if (!release_ || state_ != State::kIdle) {
    return;
  }
  std::optional<VsDrive> drive = DriveOf(letter);
  if (!drive) {
    ChooseDisk();
    return;
  }
  if (letter != disk_) {
    if (disk_) {
      package_.AsyncCall(&Package::Delete).WithArgs(Path(false));
      package_.AsyncCall(&Package::Delete).WithArgs(Path(true));
    }
    had_ = 0;
    compared_ = false;
    disk_ = letter;
    folder_ = UNSAFE_TODO(drive->folder);
    Keep();
  }
  // What is there of it already is known only now.
  Begin();
}

void Updater::AskForRoom(char letter, int64_t needed, std::function<void()> again, const std::u16string& other,
                         std::function<void()> instead) {
  std::optional<VsDrive> drive = DriveOf(letter);
  LOG(WARNING) << "vs: update: no room on " << letter << ": " << needed << " needed, " << (drive ? drive->free : -1)
               << " free";
  std::vector<Answer> answers = {{L("Cancel"), {}}};
  if (instead) {
    answers.push_back({other, std::move(instead)});
  }
  if (letter == 'C') {
    answers.push_back({L("Clear the cache"), [again] {
                         Browser::Get().ClearData(false, false, true);
                         // (There is no word when it is done.)
                         Later(3000, again);
                       }});
  }
  answers.push_back({L("Try again"), again, true});
  AskUser(L("Not enough space on disk %@", DiskName(letter)),
      L("Needed: %@", SizeText(needed, true)) + u"\n" + L("Free: %@", SizeText(drive ? drive->free : 0, false)) + u"\n\n" +
          L("Delete from it what you do not need, then try again."),
      std::move(answers));
}

// ---- fetching ------------------------------------------------------------------------------------------------------------------

void Updater::Begin() {
  again_.Stop();
  state_ = State::kFetching;
  percent_ = -1;
  tries_ = 0;
  package_.AsyncCall(&Package::Open)
      .WithArgs(base::PathExists(Path(true)) ? Path(true) : Path(false))
      .Then(base::BindOnce(&Updater::Opened, weak_.GetWeakPtr()));
}

void Updater::Opened(int64_t had) {
  if (state_ != State::kFetching) {
    return;
  }
  if (had < 0) {
    Interrupted("the file could not be made", false);
    return;
  }
  had_ = had;
  if (had_ > release_->size) {
    package_.AsyncCall(&Package::BeginAgain);
    had_ = 0;
  }
  if (had_ == release_->size) {
    Compare();
    return;
  }
  // Room: on the disk chosen, and on C: for what comes after.
  const char letter = disk_;
  std::optional<VsDrive> drive = DriveOf(letter), system = DriveOf('C');
  const int64_t needed = NeededForPackage(letter), to_install = release_->installed + kSpareToInstall;
  auto stop = [this] {
    state_ = State::kIdle;
    package_.AsyncCall(&Package::Close);
    Changed();
  };
  if (!drive || drive->free < needed) {
    stop();
    AskForRoom(letter, needed, [this, letter] { Chosen(letter); }, L("Another disk"), [this] { ChooseDisk(); });
    return;
  }
  if (!room_later_ && system && system->free < to_install) {
    stop();
    AskForRoom('C', to_install, [this, letter] { Chosen(letter); }, L("Download anyway"), [this, letter] {
      room_later_ = true;
      Chosen(letter);
    });
    return;
  }
  LOG(WARNING) << "vs: update: " << release_->version << " to " << letter << ", " << had_ << " of " << release_->size
               << " are there";
  Browser::Get().ShowNotice(L("Downloading the update. The menu shows its progress"));
  Fetch();
}

void Updater::Fetch() {
  if (state_ != State::kFetching) {
    return;
  }
  network::mojom::URLLoaderFactory* factory = Factory();
  if (!factory) {
    Interrupted("no network", false);
    return;
  }
  had_at_try_ = had_;
  auto request = RequestFor(GURL(release_->url));
  if (had_ > 0) {
    request->headers.SetHeader("Range", base::StrCat({"bytes=", base::NumberToString(had_), "-"}));
  }
  loader_ = network::SimpleURLLoader::Create(std::move(request), MISSING_TRAFFIC_ANNOTATION);
  loader_->SetOnRedirectCallback(base::BindRepeating(
      [](Updater* self, const GURL& before, const net::RedirectInfo& redirect, const network::mojom::URLResponseHead& head,
         std::vector<std::string>* removed) {
        if (!MayFetchFrom(redirect.new_url)) {
          self->Interrupted("sent to a place without https", true);
          self->Failed(L("Couldn’t download the update"));
        }
      },
      base::Unretained(this)));
  loader_->SetOnResponseStartedCallback(base::BindOnce(
      [](Updater* self, const GURL& url, const network::mojom::URLResponseHead& head) {
        // (A server that does not know of parts sends all of it.)
        int64_t first = 0, last = 0, all = 0;
        const bool part = head.headers && head.headers->response_code() == 206 &&
                          head.headers->GetContentRangeFor206(&first, &last, &all);
        if (self->had_ > 0 && (!part || first != self->had_)) {
          LOG(WARNING) << "vs: update: from its beginning again";
          self->had_ = self->had_at_try_ = 0;
          self->package_.AsyncCall(&Package::BeginAgain);
        }
      },
      base::Unretained(this)));
  stalled_.Start(FROM_HERE, base::Seconds(60), base::BindOnce(&Updater::Interrupted, base::Unretained(this), "nothing came for a minute", false));
  loader_->DownloadAsStream(factory, this);
  Progress();
}

void Updater::Progress() {
  const int percent = static_cast<int>(had_ * 100 / release_->size);
  if (percent != percent_) {
    percent_ = percent;
    if (percent % 10 == 0) {
      LOG(WARNING) << "vs: update: " << percent << "%";
    }
    Changed();
  }
}

void Updater::OnDataReceived(std::string_view data, base::OnceClosure resume) {
  stalled_.Reset();
  if (had_ + static_cast<int64_t>(data.size()) > release_->size) {
    Interrupted("more came than there should be", true);
    package_.AsyncCall(&Package::Delete).WithArgs(Path(false));
    had_ = 0;
    Failed(L("Couldn’t download the update"));
    return;
  }
  package_.AsyncCall(&Package::Write)
      .WithArgs(std::string(data))
      .Then(base::BindOnce(&Updater::OnWritten, weak_try_.GetWeakPtr(), static_cast<int64_t>(data.size()), std::move(resume)));
}

void Updater::OnWritten(int64_t size, base::OnceClosure resume, bool written) {
  if (!written) {
    const char letter = disk_;
    Interrupted("the disk took no more", true);
    AskForRoom(letter, NeededForPackage(letter), [this, letter] { Chosen(letter); }, L("Another disk"),
               [this] { ChooseDisk(); });
    return;
  }
  had_ += size;
  Progress();
  std::move(resume).Run();
}

void Updater::OnRetry(base::OnceClosure start_retry) {
  // (None are asked for: here they go on where the last one was.)
  std::move(start_retry).Run();
}

void Updater::OnComplete(bool success) {
  stalled_.Stop();
  const int error = loader_->NetError();
  const network::mojom::URLResponseHead* head = loader_->ResponseInfo();
  const int code = head && head->headers ? head->headers->response_code() : 0;
  if (had_ == release_->size) {
    loader_.reset();
    Compare();
    return;
  }
  if (code == 416) {
    package_.AsyncCall(&Package::BeginAgain);
    had_ = 0;
  }
  // (Not there, or not for us: asking again changes nothing.)
  const bool refused = code == 403 || code == 404 || code == 410;
  Interrupted(base::StrCat({net::ErrorToString(error), ", ", base::NumberToString(code)}), refused);
  if (refused) {
    Failed(L("Couldn’t download the update"));
  }
}

// |final|: it does not go on by itself; what there is of the package stays.
void Updater::Interrupted(const std::string& why, bool final) {
  LOG(WARNING) << "vs: update: " << why << ", at " << had_ << " of " << (release_ ? release_->size : 0);
  weak_try_.InvalidateWeakPtrs();
  stalled_.Stop();
  again_.Stop();
  loader_.reset();
  // (What was being written then may be there and not be counted.)
  if (!final) {
    // (One that brought something on is no failure: the next is asked for soon.)
    tries_ = had_ - had_at_try_ >= kMB / 4 ? 1 : tries_ + 1;
  }
  if (final || tries_ >= kTries) {
    state_ = State::kIdle;
    package_.AsyncCall(&Package::Close);
    Changed();
    if (!final) {
      Failed(L("Couldn’t download the update"));
    }
    return;
  }
  static constexpr int kWait[] = {2, 5, 15, 30, 60, 60};
  again_.Start(FROM_HERE, base::Seconds(UNSAFE_TODO(kWait[tries_ - 1])), base::BindOnce(
      [](Updater* self) {
        self->package_.AsyncCall(&Package::Open)
            .WithArgs(self->Path(false))
            .Then(base::BindOnce(
                [](base::WeakPtr<Updater> self, int64_t had) {
                  if (self && self->state_ == State::kFetching && had >= 0) {
                    self->had_ = had;
                    self->Fetch();
                  } else if (self && self->state_ == State::kFetching) {
                    self->Interrupted("the file could not be opened", false);
                  }
                },
                self->weak_.GetWeakPtr()));
      },
      base::Unretained(this)));
}

void Updater::Failed(const std::u16string& title) {
  WhenFree([this, title] {
    AskUser(title, had_ > 0 ? L("What was downloaded is kept, and the download will go on from there.") : std::u16string(),
        {{L("Later"), {}}, {L("Try again"), [this] {
                              if (release_ && disk_) {
                                Chosen(disk_);
                              }
                            }, true}});
  });
}

// ---- and installing it -----------------------------------------------------------------------------------------------------------

void Updater::Compare() {
  state_ = State::kComparing;
  Changed();
  package_.AsyncCall(&Package::Compare)
      .WithArgs(Path(false), Path(true), release_->sha256)
      .Then(base::BindOnce(&Updater::Compared, weak_.GetWeakPtr()));
}

void Updater::Compared(int result) {
  state_ = State::kIdle;
  if (!release_) {
    return;
  }
  LOG(WARNING) << "vs: update: the package is " << (result == Package::kRight ? "right" : result == Package::kWrong ? "wrong" : "not to be read");
  compared_ = result == Package::kRight;
  Changed();
  if (compared_) {
    WhenFree([this] { OfferInstall(); });
    return;
  }
  had_ = 0;
  WhenFree([this] {
    AskUser(L("The downloaded package is damaged"), L("It was deleted. Download it again?"),
        {{L("Later"), {}}, {L("Try again"), [this] {
                              if (release_ && disk_) {
                                Chosen(disk_);
                              }
                            }, true}});
  });
}

void Updater::OfferInstall() {
  if (!release_ || !compared_ || state_ != State::kIdle) {
    return;
  }
  AskUser(L("The update is ready"),
      L("Venetium will close, and the phone will ask whether to install it. Your tabs, history and sign-ins stay."),
      {{L("Later"), {}}, {L("Install"), [this] { Install(); }, true}});
}

void Updater::Install() {
  if (!release_ || !compared_) {
    return;
  }
  const int64_t needed = release_->installed + kSpareToInstall;
  std::optional<VsDrive> system = DriveOf('C');
  if (system && system->free < needed) {
    AskForRoom('C', needed, [this] { Install(); }, std::u16string(), {});
    return;
  }
  const std::string path = Path(true).value();
  const long error = vs_syscall(VS_APP_install, reinterpret_cast<long>(path.data()), static_cast<long>(path.size()), 0, 0, 0, 0);
  LOG(WARNING) << "vs: update: the installer has " << path << ": " << error;
  if (error) {
    AskUser(L("Couldn’t open the installer"), L("Open this file in the phone’s file manager: %@", ShownPath()), {{L("Close"), {}}});
    return;
  }
  Browser::Get().Exit();
}

}  // namespace venetium
