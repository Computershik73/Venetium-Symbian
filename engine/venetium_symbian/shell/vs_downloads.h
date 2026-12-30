// Copyright 2026 The Venetium-symbian Authors. GPL-3.0 (see LICENSE).
//
// Files of the web's onto the phone, and the phone's to the web. A download asks
// first, to which disk too; the list of them tells how far each is, and has the
// phone open what is there. Chromium's own downloads (components/download) do the
// fetching: they go on where they broke off, and keep the page's cookies.
#ifndef VENETIUM_SYMBIAN_SHELL_VS_DOWNLOADS_H_
#define VENETIUM_SYMBIAN_SHELL_VS_DOWNLOADS_H_

#include <map>
#include <memory>
#include <string>
#include <vector>

#include "base/callback_list.h"
#include "base/files/file_path.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/no_destructor.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "components/download/public/common/download_item.h"
#include "components/download/public/common/download_target_info.h"
#include "content/public/browser/download_manager_delegate.h"
#include "third_party/blink/public/mojom/choosers/file_chooser.mojom-forward.h"
#include "url/gurl.h"

namespace content {
class FileSelectListener;
class RenderFrameHost;
class WebContents;
}  // namespace content

namespace venetium {

class Downloads : public download::DownloadItem::Observer {
 public:
  enum class State { kAsked, kRunning, kDone, kFailed, kStopped };
  struct File {
    int number = 0;  // its own, for as long as the browser runs
    State state = State::kAsked;
    std::u16string name;
    base::FilePath path;
    std::string url;
    int64_t size = 0, had = 0;  // 0: it is not known
    double time = 0;
    raw_ptr<download::DownloadItem> item = nullptr;
  };
  static Downloads& Get();

  // Newest first.
  const std::vector<std::unique_ptr<File>>& files() const { return files_; }
  bool Running() const;
  // For the menu: "Downloads", or how far they are.
  std::u16string Line() const;
  base::CallbackListSubscription Listen(base::RepeatingClosure changed) { return changed_.Add(std::move(changed)); }

  void Fetch(content::WebContents* contents, const GURL& url);
  void SavePicture(content::RenderFrameHost* frame, const GURL& url);
  // What a tap on it in the list is for.
  void Ask(int number);
  void Forget(int number);
  void ForgetDone();

  // --- from the manager's delegate ---
  void Determine(download::DownloadItem* item, download::DownloadTargetCallback callback);
  // Where a file is until one has said where it is to go.
  base::FilePath FolderAtFirst();

 private:
  friend class base::NoDestructor<Downloads>;
  Downloads();
  ~Downloads() override;
  File* Find(int number);
  File* Find(const download::DownloadItem* item);
  void AskWhere(int number, char letter);
  void AskDisk(int number);
  void Accept(int number, char letter);
  void Refuse(int number);
  void Open(int number);
  void Again(int number);
  void Update(File* file);
  void Changed(bool keep);
  void Load();
  void Keep();

  // download::DownloadItem::Observer:
  void OnDownloadUpdated(download::DownloadItem* item) override;
  void OnDownloadDestroyed(download::DownloadItem* item) override;

  std::vector<std::unique_ptr<File>> files_;
  std::map<int, download::DownloadTargetCallback> asked_;
  int last_number_ = 0;
  base::RepeatingClosureList changed_;
  base::OneShotTimer tell_timer_;
  base::WeakPtrFactory<Downloads> weak_{this};
};

content::DownloadManagerDelegate* DownloadDelegate();

// The list (Browser::ShowDownloads).
void OpenDownloads();

// A page's <input type="file">: the phone's folders, as a list (vs_file_picker.cc).
void PickFiles(scoped_refptr<content::FileSelectListener> listener, const blink::mojom::FileChooserParams& params);

}  // namespace venetium

#endif  // VENETIUM_SYMBIAN_SHELL_VS_DOWNLOADS_H_
