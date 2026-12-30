// Copyright 2026 The Venetium-symbian Authors. GPL-3.0 (see LICENSE).
//
// Newer versions of Venetium, from its releases on GitHub: looked for once a day,
// told of at each start until the phone has them, and never fetched unasked.
//
// The package goes to the disk the user chooses, and is what GitHub says it is
// (SHA-256) before the phone's own installer is given it. Venetium itself is on
// disk C: always: Symbian reads the engine's code piece by piece from there only
// (the package says so, tools/build-sis.sh). While it is installed the old engine
// and the new one are both there, so C: needs room for a whole one more.
#ifndef VENETIUM_SYMBIAN_SHELL_VS_UPDATE_H_
#define VENETIUM_SYMBIAN_SHELL_VS_UPDATE_H_

#include <stdint.h>

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/callback_list.h"
#include "base/files/file.h"
#include "base/files/file_path.h"
#include "base/memory/weak_ptr.h"
#include "base/no_destructor.h"
#include "base/threading/sequence_bound.h"
#include "base/timer/timer.h"
#include "services/network/public/cpp/simple_url_loader_stream_consumer.h"
#include "venetium_symbian/shell/vs_app.h"

namespace network {
class SimpleURLLoader;
}

namespace venetium {

// "150.7871.222.7": Chromium's version and the package's number (tools/version.sh).
// The program around the engine says it, for the number is the package's.
const std::string& OwnVersion();

class Updater : public network::SimpleURLLoaderStreamConsumer {
 public:
  static Updater& Get();

  // Once, when the browser is there.
  void Start();
  // |asked|: by the user, who is told how it went.
  void Check(bool asked);
  // For the menu and "About Venetium"; empty where there is no newer version.
  std::u16string Line() const;
  // What a tap on that line is for: the question that comes next.
  void GoOn();
  base::CallbackListSubscription Listen(base::RepeatingClosure changed) { return changed_.Add(std::move(changed)); }

  // Lets the package be written, and compared with what it should be, elsewhere.
  class Package;

 private:
  friend class base::NoDestructor<Updater>;
  enum class State { kIdle, kChecking, kFetching, kComparing };
  struct Release {
    std::string version, url, sha256;
    int64_t size = 0;       // the package's
    int64_t installed = 0;  // what it takes on C:
  };
  Updater();
  ~Updater() override;

  static std::optional<Release> Read(const std::string& json);
  void CheckLater();
  void Checked(bool asked, std::optional<std::string> json);
  void Load();
  void Keep();
  void Forget();
  void Changed();
  // Once nothing else lies over the browser and nobody types.
  void WhenFree(std::function<void()> action);
  void TryNow();

  void Offer();
  void ChooseDisk();
  void Chosen(char letter);
  void AskForRoom(char letter, int64_t needed, std::function<void()> again, const std::u16string& other,
                  std::function<void()> instead);
  int64_t NeededForPackage(char letter) const;

  void Begin();
  void Opened(int64_t had);
  void Fetch();
  void Progress();
  void Interrupted(const std::string& why, bool final);
  void Failed(const std::u16string& title);
  void Compare();
  void Compared(int result);
  void OfferInstall();
  void Install();

  // network::SimpleURLLoaderStreamConsumer:
  void OnDataReceived(std::string_view data, base::OnceClosure resume) override;
  void OnComplete(bool success) override;
  void OnRetry(base::OnceClosure start_retry) override;
  void OnWritten(int64_t size, base::OnceClosure resume, bool written);

  base::FilePath Path(bool whole) const;
  std::u16string ShownPath() const;

  State state_ = State::kIdle;
  std::optional<Release> release_;
  bool compared_ = false;       // in this run: the package is the right one
  bool room_later_ = false;     // the user will make room on C: before it is installed
  char disk_ = 0;
  std::string folder_;
  int64_t had_ = 0;             // of the package, on the disk
  int64_t had_at_try_ = 0;
  int tries_ = 0;
  int percent_ = -1;
  std::unique_ptr<network::SimpleURLLoader> check_, loader_;
  base::SequenceBound<Package> package_;
  base::OneShotTimer again_, stalled_, day_, free_timer_;
  std::function<void()> when_free_;
  base::RepeatingClosureList changed_;
  base::WeakPtrFactory<Updater> weak_{this};
  base::WeakPtrFactory<Updater> weak_try_{this};
};

}  // namespace venetium

#endif  // VENETIUM_SYMBIAN_SHELL_VS_UPDATE_H_
