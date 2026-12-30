// Copyright 2026 The Venetium-symbian Authors. GPL-3.0 (see LICENSE).
//
// A page's own menu, of a long press on a link or on text (in place of
// content/shell/browser/shell_web_contents_view_delegate_aura.cc). For text Aura asks
// for a menu of its own kind, beside what is chosen and its two handles, each time
// they were moved.

#include <memory>
#include <utility>

#include "base/no_destructor.h"
#include "base/strings/utf_string_conversions.h"
#include "content/public/browser/context_menu_params.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_view_delegate.h"
#include "content/public/common/referrer.h"
#include "ui/aura/window.h"
#include "ui/base/page_transition_types.h"
#include "ui/touch_selection/touch_editing_controller.h"
#include "ui/touch_selection/touch_selection_menu_runner.h"
#include "venetium_symbian/shell/vs_browser.h"
#include "venetium_symbian/shell/vs_downloads.h"
#include "venetium_symbian/shell/vs_strings.h"

namespace content {

namespace {

class ViewDelegate : public WebContentsViewDelegate {
 public:
  explicit ViewDelegate(WebContents* web_contents) : web_contents_(web_contents) {}

  void ShowContextMenu(RenderFrameHost& render_frame_host, const ContextMenuParams& params) override {
    using venetium::Browser;
    using venetium::L;
    std::vector<std::pair<std::u16string, venetium::Action>> commands;
    std::u16string title;
    const GURL link = params.link_url;
    if (link.is_valid()) {
      // (Two lines of it show, and a data: address may be a megabyte.)
      title = base::UTF8ToUTF16(link.possibly_invalid_spec().substr(0, 200));
      commands.emplace_back(L("Open in new tab"), [link] { Browser::Get().OpenInNewTab(link); });
      commands.emplace_back(L("Open"), [link, weak = web_contents_->GetWeakPtr()] {
        if (weak) {
          weak->GetController().LoadURL(link, Referrer(), ui::PAGE_TRANSITION_LINK, std::string());
        }
      });
      commands.emplace_back(L("Copy link"), [link] {
        venetium::CopyText(link.spec());
        Browser::Get().ShowNotice(L("Link copied"));
      });
    }
    if (link.SchemeIsHTTPOrHTTPS()) {
      commands.emplace_back(L("Download link"), [link, weak = web_contents_->GetWeakPtr()] {
        venetium::Downloads::Get().Fetch(weak.get(), link);
      });
    }
    if (params.has_image_contents && params.src_url.is_valid()) {
      if (title.empty()) {
        title = base::UTF8ToUTF16(params.src_url.possibly_invalid_spec().substr(0, 200));
      }
      commands.emplace_back(L("Save picture"), [picture = params.src_url, id = render_frame_host.GetGlobalId()] {
        venetium::Downloads::Get().SavePicture(RenderFrameHost::FromID(id), picture);
      });
    }
    if (!params.selection_text.empty()) {
      commands.emplace_back(L("Copy"), [text = base::UTF16ToUTF8(params.selection_text)] {
        venetium::CopyText(text);
        Browser::Get().ForgetSelection();
      });
    }
    const gfx::Point page = venetium::Root::Get().page().origin();
    Browser::Get().ShowContextMenu(gfx::Point(page.x() + params.x, page.y() + params.y), title, std::move(commands));
  }

 private:
  raw_ptr<WebContents> web_contents_;
};

class SelectionMenu : public ui::TouchSelectionMenuRunner {
 public:
  bool IsMenuAvailable(const ui::TouchSelectionMenuClient* client, bool can_paste) const override {
    return client->IsCommandIdEnabled(std::to_underlying(ui::TouchEditable::MenuCommands::kCopy), can_paste);
  }
  void OpenMenu(base::WeakPtr<ui::TouchSelectionMenuClient> client, const gfx::Rect& anchor_rect,
                const gfx::Size& handle_image_size, aura::Window* context, bool can_paste) override {
    const std::u16string text = client ? client->GetSelectedText() : std::u16string();
    // (Aura shows it again after each scroll; here it is a card that has to be
    // closed: once for each text that is chosen.)
    if (text.empty() || (text == last_text_ && venetium::Browser::Get().PageWasScrolled())) {
      return;
    }
    last_text_ = text;
    const gfx::Point page = venetium::Root::Get().page().origin();
    number_ = venetium::Browser::Get().ShowContextMenu(
        gfx::Point(page.x() + anchor_rect.CenterPoint().x(), page.y() + anchor_rect.bottom()), std::u16string(),
        {{venetium::L("Copy"), [text = base::UTF16ToUTF8(text)] {
            venetium::CopyText(text);
            venetium::Browser::Get().ForgetSelection();
          }}});
  }
  // (Not a link's, which is there while the finger still rests on it.)
  void CloseMenu() override {
    if (IsRunning()) {
      venetium::Browser::Get().HideContextMenu(number_);
    }
  }
  bool IsRunning() const override { return number_ && venetium::Browser::Get().HasContextMenu(number_); }

 private:
  std::u16string last_text_;
  int number_ = 0;
};

}  // namespace

std::unique_ptr<WebContentsViewDelegate> CreateShellWebContentsViewDelegate(WebContents* web_contents) {
  static base::NoDestructor<SelectionMenu> selection_menu;  // (Its making makes it known.)
  return std::make_unique<ViewDelegate>(web_contents);
}

}  // namespace content
