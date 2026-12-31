// Copyright 2026 The Venetium-symbian Authors. GPL-3.0 (see LICENSE).
//
// content_shell's platform delegate for Venetium on Symbian: every Shell is a
// tab of the browser (vs_browser.h); their pages share one Aura window, as large as
// the page's place on the screen. Touches, keys and commands come from the program
// around the engine (vs_app.h).

#include "content/shell/browser/shell_platform_delegate.h"

#include <sys/eventfd.h>
#include <unistd.h>

#include <map>
#include <memory>
#include <string>
#include <utility>

#include "base/command_line.h"
#include "base/files/file_descriptor_watcher_posix.h"
#include "base/functional/bind.h"
#include "base/logging.h"
#include "base/memory/raw_ptr.h"
#include "base/no_destructor.h"
#include "base/strings/strcat.h"
#include "base/strings/string_util.h"
#include "base/strings/stringprintf.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/single_thread_task_runner.h"
#include "base/time/time.h"
#include "base/trace_event/memory_dump_manager.h"
#include "base/trace_event/process_memory_dump.h"
#include "cc/trees/render_frame_metadata.h"
#include "content/browser/renderer_host/render_widget_host_impl.h"
#include "content/public/browser/javascript_dialog_manager.h"
#include "content/public/browser/render_frame_metadata_provider.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/browser/render_view_host.h"
#include "content/public/browser/ssl_status.h"
#include "net/cert/cert_status_flags.h"
#include "content/public/browser/render_widget_host.h"
#include "content/public/browser/render_widget_host_view.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_observer.h"
#include "content/shell/browser/shell.h"
#include "content/shell/browser/shell_platform_data_aura.h"
#include "net/base/url_util.h"
#include "third_party/blink/public/common/user_agent/user_agent_metadata.h"
#include "third_party/blink/public/mojom/frame/find_in_page.mojom.h"
#include "third_party/blink/public/common/page/page_zoom.h"
#include "ui/aura/client/focus_client.h"
#include "ui/aura/env.h"
#include "ui/aura/window.h"
#include "ui/aura/window_event_dispatcher.h"
#include "ui/aura/window_tree_host.h"
#include "ui/base/ime/input_method.h"
#include "ui/base/ime/input_method_observer.h"
#include "ui/base/ime/text_input_client.h"
#include "ui/events/event.h"
#include "ui/events/keycodes/dom/dom_code.h"
#include "ui/events/keycodes/keyboard_code_conversion.h"
#include "url/gurl.h"
#include "url/url_constants.h"
#include "venetium_symbian/shell/vs_app.h"
#include "venetium_symbian/shell/vs_browser.h"
#include "venetium_symbian/shell/vs_heap.h"
#include "venetium_symbian/shell/vs_strings.h"
#include "venetium_symbian/shell/vs_ui.h"

extern "C" long vs_syscall(long n, long a, long b, long c, long d, long e, long f);

namespace content {

namespace {

void Tell(VsTell what, int tab, const std::string& text = std::string(), int a = 0, int b = 0) {
  vs_syscall(VS_APP_tell, what, tab, reinterpret_cast<long>(text.c_str()), text.size(), a, b);
}

// Who holds the engine's memory, by the accounts its allocators and caches keep
// for Chromium's own tools: all of 200 KB and more. An account of one of many
// things (a tile, a kind of block, an isolate) is added to the others' of its kind.
std::string AccountName(const std::string& name) {
  static constexpr const char* kOneOfMany[] = {"0x", "/resource_", "/mailbox_", "/segment_", "/bucket", "/image_", "/provider_", "/client_"};
  size_t end = name.size();
  for (const char* one : kOneOfMany) {
    end = std::min(end, name.find(one));
  }
  return name.substr(0, end);
}

void TellMemory() {
  venetium::Heap::Get().Tell();
  using base::trace_event::MemoryAllocatorDump;
  static uint64_t number = 0;
  base::trace_event::MemoryDumpManager::GetInstance()->CreateProcessDump(
      {++number, base::trace_event::MemoryDumpType::kExplicitlyTriggered,
       base::trace_event::MemoryDumpLevelOfDetail::kDetailed,
       base::trace_event::MemoryDumpDeterminism::kNone},
      base::BindOnce([](base::trace_event::ProcessMemoryDumpOutcome, uint64_t,
                        std::unique_ptr<base::trace_event::ProcessMemoryDump> dump) {
        if (!dump) {
          LOG(WARNING) << "memory: no accounts";
          return;
        }
        std::string text;
        std::map<std::string, std::pair<uint64_t, uint64_t>> sums;
        for (const auto& [name, account] : dump->allocator_dumps()) {
          uint64_t size = 0, objects = 0;
          for (const MemoryAllocatorDump::Entry& entry : account->entries()) {
            if (entry.name == MemoryAllocatorDump::kNameSize) {
              size = entry.value_uint64;
            } else if (entry.name == "allocated_objects_size") {
              objects = entry.value_uint64;
            }
          }
          // (Shared memory is told of by those who use it.)
          if (!name.starts_with("global/") && !name.starts_with("shared_memory/")) {
            auto& sum = sums[AccountName(name)];
            sum.first += size;
            sum.second += objects;
          }
        }
        for (const auto& [name, sum] : sums) {
          if (sum.first >= 200 * 1024) {
            base::StringAppendF(&text, "\n  %6u KB", static_cast<unsigned>(sum.first / 1024));
            if (sum.second) {
              base::StringAppendF(&text, " (objects %u)", static_cast<unsigned>(sum.second / 1024));
            }
            base::StrAppend(&text, {" ", name});
          }
        }
        LOG(WARNING) << "memory by owner:" << text;
      }));
}

// alert(), confirm() and prompt(): one at a time.
class Dialogs : public JavaScriptDialogManager {
 public:
  static Dialogs& Get() {
    static base::NoDestructor<Dialogs> dialogs;
    return *dialogs;
  }

  // JavaScriptDialogManager:
  void RunJavaScriptDialog(WebContents* web_contents, RenderFrameHost* frame, JavaScriptDialogType type,
                           const std::u16string& message, const std::u16string& prompt,
                           DialogClosedCallback callback, bool* did_suppress_message) override {
    if (callback_) {  // (Another tab's is still there: the new one is as if refused.)
      std::move(callback).Run(false, std::u16string());
      return;
    }
    asking_ = web_contents;
    callback_ = std::move(callback);
    const int number = ++number_;
    auto text = type == JAVASCRIPT_DIALOG_TYPE_PROMPT ? std::make_shared<std::u16string>(prompt) : nullptr;
    auto answer = [this, number, text](bool yes) {
      if (number == number_ && callback_) {
        std::move(callback_).Run(yes, text ? *text : std::u16string());
      }
    };
    std::vector<venetium::Answer> answers;
    if (type != JAVASCRIPT_DIALOG_TYPE_ALERT) {
      answers.push_back({venetium::L("Cancel"), [answer] { answer(false); }});
    }
    answers.push_back({u"OK", [answer] { answer(true); }, true});
    venetium::Ask(base::UTF8ToUTF16(frame->GetLastCommittedOrigin().host()), message, std::move(answers), text);
  }
  // (As Safari on a phone: nobody is held on a page.)
  void RunBeforeUnloadDialog(WebContents* web_contents, RenderFrameHost* frame, bool is_reload,
                             DialogClosedCallback callback) override {
    std::move(callback).Run(true, std::u16string());
  }
  bool HandleJavaScriptDialog(WebContents* web_contents, bool accept, const std::u16string* prompt) override {
    if (!callback_ || web_contents != asking_) {
      return false;
    }
    std::move(callback_).Run(accept, prompt ? *prompt : std::u16string());
    return true;
  }
  void CancelDialogs(WebContents* web_contents, bool reset_state) override {
    if (web_contents == asking_) {
      asking_ = nullptr;
      callback_.Reset();
    }
  }

 private:
  raw_ptr<WebContents> asking_ = nullptr;
  DialogClosedCallback callback_;
  int number_ = 0;
};

// The one window with the page in front, and the way of the program's commands.
class Window : public ui::InputMethodObserver, public venetium::PageHost, public RenderFrameMetadataProvider::Observer {
 public:
  static Window& Get() {
    static base::NoDestructor<Window> window;
    return *window;
  }

  void Start(ShellPlatformDataAura* aura) {
    aura_ = aura;
    aura_->host()->GetInputMethod()->AddObserver(this);
    venetium::Browser::Get().Start(this);
    event_fd_ = eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC);
    watch_ = base::FileDescriptorWatcher::WatchReadable(
        event_fd_, base::BindRepeating(&Window::TakeCommands, base::Unretained(this)));
    vs_syscall(VS_APP_ready, event_fd_, 0, 0, 0, 0, 0);
  }

  // venetium::PageHost:
  void ShowPage(Shell* shell) override;
  void SetPageSize(const gfx::Size& size) override;
  void TypeInPage(const std::u16string& text) override;
  void EnterInPage() override;
  void LeaveField() override;

  void Forget(Shell* shell) {
    if (shown_ == shell) {
      Observe(nullptr);
      shown_ = nullptr;
    }
  }
  // The window is always the active one, and the page in front has its focus: no
  // toolkit is there to give it when a finger or a new page comes.
  void GiveFocus() {
    RenderWidgetHostView* view = shown_ ? shown_->web_contents()->GetRenderWidgetHostView() : nullptr;
    if (view && !view->HasFocus()) {
      view->Focus();
    }
  }
  aura::WindowTreeHost* host() { return aura_->host(); }

  // ui::InputMethodObserver:
  void OnFocus() override {}
  void OnBlur() override {}
  void OnCaretBoundsChanged(const ui::TextInputClient* client) override {
    venetium::Browser::Get().CaretMoved(client ? client->GetCaretBounds() : gfx::Rect());
  }
  void OnInputMethodDestroyed(const ui::InputMethod* input_method) override {}
  void OnTextInputStateChanged(const ui::TextInputClient* client) override {
    const int type = client ? client->GetTextInputType() : 0;
    const int mode = client ? client->GetTextInputMode() : 0;
    if (type != input_type_ || mode != input_mode_) {
      input_type_ = type;
      input_mode_ = mode;
      if (!type) {
        venetium::Browser::Get().PageFieldGone();
        Tell(VS_TELL_KEYBOARD, 0, "", 0, 0);
      }
    }
  }
  void OnVirtualKeyboardVisibilityChangedIfEnabled(bool should_show) override {
    if (should_show && venetium::Root::Get().field()) {
      return;  // (The interface's own field has it.)
    }
    std::string text;
    gfx::Range all;
    std::u16string wide;
    ui::TextInputClient* client = host()->GetInputMethod()->GetTextInputClient();
    if (should_show && client && client->GetTextRange(&all) && client->GetTextFromRange(all, &wide)) {
      text = base::UTF16ToUTF8(wide);
    }
    if (should_show && input_type_ != ui::TEXT_INPUT_TYPE_PASSWORD) {
      if (client) {
        page_text_ = wide;
        page_at_end_ = true;
        // (What is typed comes to the end of what is there, as in the bar.)
        client->SetEditableSelectionRange(gfx::Range(wide.size()));
        venetium::Browser::Get().CaretMoved(client->GetCaretBounds());
        venetium::Browser::Get().EditInPage(
            wide, input_type_ == ui::TEXT_INPUT_TYPE_TEXT_AREA || input_type_ == ui::TEXT_INPUT_TYPE_CONTENT_EDITABLE);
      }
      return;
    }
    // (Letters that are not to be seen are for an editor of the phone's own.)
    Tell(VS_TELL_KEYBOARD, 0, text, should_show ? input_type_ : 0, input_mode_);
  }

  // RenderFrameMetadataProvider::Observer:
  void OnRenderFrameMetadataChangedBeforeActivation(const cc::RenderFrameMetadata& metadata) override {}
  void OnRenderFrameMetadataChangedAfterActivation(base::TimeTicks activation_time) override {
    if (observed_ && shown_) {
      const cc::RenderFrameMetadata& metadata = observed_->render_frame_metadata_provider()->LastRenderFrameMetadata();
      // (Of a toolbar at the bottom too: cc's layer_tree_host_impl.cc.)
      if (metadata.top_controls_height > 0) {
        venetium::Browser::Get().ControlsShown(shown_, metadata.top_controls_shown_ratio);
      }
    }
  }
  void OnRenderFrameSubmission() override {}
  void OnLocalSurfaceIdChanged(const cc::RenderFrameMetadata& metadata) override {}

 private:
  void TakeCommands();
  void Do(const VsCommand& command);
  void Touch(const VsCommand& command);
  void Key(const VsCommand& command);
  void PressKey(ui::KeyboardCode code);
  void Observe(RenderWidgetHost* page);

  raw_ptr<ShellPlatformDataAura> aura_ = nullptr;
  int event_fd_ = -1;
  std::unique_ptr<base::FileDescriptorWatcher::Controller> watch_;
  raw_ptr<Shell> shown_ = nullptr;
  base::WeakPtr<RenderWidgetHostImpl> observed_;
  gfx::Size page_size_;
  int fingers_ = 0;  // on the page, one bit each
  gfx::Point began_at_;
  int input_type_ = 0;
  int input_mode_ = 0;
  std::u16string page_text_;  // the field's, as the bar has it
  bool page_at_end_ = true;   // its caret
};

// As if by a keyboard where that is so: a page may look at each letter.
void Window::TypeInPage(const std::u16string& text) {
  ui::TextInputClient* client = shown_ ? host()->GetInputMethod()->GetTextInputClient() : nullptr;
  if (!client) {
    return;
  }
  GiveFocus();
  const std::u16string before = std::exchange(page_text_, text);
  constexpr auto kAfter = ui::TextInputClient::InsertTextCursorBehavior::kMoveCursorAfterText;
  if (!page_at_end_ || !(text.starts_with(before) || before.starts_with(text))) {
    // (Only what has changed, wherever that is.)
    const size_t shorter = std::min(text.size(), before.size());
    size_t same = 0, end = 0;
    while (same < shorter && text[same] == before[same]) {
      ++same;
    }
    while (end < shorter - same && text[text.size() - 1 - end] == before[before.size() - 1 - end]) {
      ++end;
    }
    const std::u16string fresh = text.substr(same, text.size() - end - same);
    const gfx::Range old(same, before.size() - end);
    if (old.is_empty() && fresh.empty()) {
      return;
    }
    client->SetEditableSelectionRange(old);
    if (fresh.empty()) {
      PressKey(ui::VKEY_BACK);
    } else {
      client->InsertText(fresh, kAfter);
    }
    page_at_end_ = end == 0;
  } else if (text.starts_with(before)) {
    if (text.size() > before.size()) {
      client->InsertText(text.substr(before.size()), kAfter);
    }
  } else if (before.starts_with(text) && before.size() - text.size() <= 3) {
    for (size_t i = text.size(); i < before.size(); ++i) {
      PressKey(ui::VKEY_BACK);
    }
  } else {
    shown_->web_contents()->SelectAll();
    client->InsertText(text, kAfter);
  }
}

void Window::PressKey(ui::KeyboardCode code) {
  for (ui::EventType type : {ui::EventType::kKeyPressed, ui::EventType::kKeyReleased}) {
    ui::KeyEvent event(type, code, ui::UsLayoutKeyboardCodeToDomCode(code), 0);
    host()->SendEventToSink(&event);
  }
}

void Window::EnterInPage() {
  GiveFocus();
  PressKey(ui::VKEY_RETURN);
}

void Window::LeaveField() {
  if (shown_) {
    shown_->web_contents()->ClearFocusedElement();
  }
}

void Window::Observe(RenderWidgetHost* page) {
  RenderWidgetHostImpl* next = page ? RenderWidgetHostImpl::From(page) : nullptr;
  if (observed_.get() == next) {
    return;
  }
  if (observed_) {
    observed_->render_frame_metadata_provider()->RemoveObserver(this);
  }
  observed_ = next ? next->GetWeakPtr() : nullptr;
  if (observed_) {
    observed_->render_frame_metadata_provider()->AddObserver(this);
  }
}

void Window::ShowPage(Shell* shell) {
  if (shown_ != shell) {
    if (shown_) {
      Observe(nullptr);
      shown_->web_contents()->GetNativeView()->Hide();
      shown_->web_contents()->WasHidden();
    }
    shown_ = shell;
    vs_syscall(VS_APP_page_gone, 0, 0, 0, 0, 0, 0);
    if (!shell) {
      return;
    }
    aura::Window* page = shell->web_contents()->GetNativeView();
    aura::Window* root = host()->window();
    if (!root->Contains(page)) {
      root->AddChild(page);
    }
    page->SetBounds(gfx::Rect(root->bounds().size()));
    page->Show();
    shell->web_contents()->WasShown();
  }
  if (shell) {
    GiveFocus();
    if (RenderWidgetHostView* view = shell->web_contents()->GetRenderWidgetHostView()) {
      Observe(view->GetRenderWidgetHost());
    }
  }
}

void Window::SetPageSize(const gfx::Size& size) {
  if (size == page_size_ || size.IsEmpty()) {
    return;
  }
  page_size_ = size;
  host()->SetBoundsInPixels(gfx::Rect(size));
  if (shown_) {
    shown_->web_contents()->GetNativeView()->SetBounds(gfx::Rect(host()->window()->bounds().size()));
  }
}

void Window::TakeCommands() {
  uint64_t count = 0;
  if (read(event_fd_, &count, sizeof(count)) < 0) {
    return;
  }
  static VsCommand command;
  while (vs_syscall(VS_APP_next, reinterpret_cast<long>(&command), 0, 0, 0, 0, 0) == 1) {
    Do(command);
  }
}

// A finger is the interface's or the page's from its first touch on.
void Window::Touch(const VsCommand& command) {
  static constexpr ui::EventType kTypes[] = {ui::EventType::kTouchPressed, ui::EventType::kTouchMoved,
                                             ui::EventType::kTouchReleased, ui::EventType::kTouchCancelled};
  if (command.a < 0 || command.a > 3 || command.d < 0 || command.d > 9) {
    return;
  }
  const gfx::Point at(command.b, command.c);
  venetium::Root& root = venetium::Root::Get();
  const int finger = 1 << command.d;
  if (command.a == 0) {
    if (command.d == 0 ? root.Touch(0, at) : root.HasTouch() || !fingers_) {
      return;
    }
    if (!shown_ || !root.page().Contains(at)) {
      return;
    }
    fingers_ |= finger;
    began_at_ = at;
    GiveFocus();
    if (command.d == 0) {
      venetium::Browser::Get().PageDragged(true);
    }
  } else if (!(fingers_ & finger)) {
    if (command.d == 0) {
      root.Touch(command.a, at);
    }
    return;
  }
  if (command.a == 1 && (at - began_at_).Length() > venetium::P(10)) {
    venetium::Browser::Get().PageFingerMoved();
  }
  // (Both clocks count from the phone's start, in milliseconds.)
  const gfx::PointF in_page(at.x() - root.page().x(), at.y() - root.page().y());
  ui::TouchEvent event(kTypes[command.a], in_page, in_page, base::TimeTicks::Now(),
                       ui::PointerDetails(ui::EventPointerType::kTouch, command.d));
  host()->SendEventToSink(&event);
  if (command.a >= 2) {
    fingers_ &= ~finger;
    if (command.d == 0) {
      venetium::Browser::Get().PageDragged(false);
    }
  }
}

void Window::Key(const VsCommand& command) {
  const auto code = static_cast<ui::KeyboardCode>(command.a);
  ui::KeyEvent event(command.b ? ui::EventType::kKeyPressed : ui::EventType::kKeyReleased, code,
                     ui::UsLayoutKeyboardCodeToDomCode(code), command.c);
  host()->SendEventToSink(&event);
}

void Window::Do(const VsCommand& command) {
  venetium::Browser& browser = venetium::Browser::Get();
  venetium::Root& root = venetium::Root::Get();
  const std::string text(command.text, command.length);
  const std::u16string wide = base::UTF8ToUTF16(text);
  WebContents* page = shown_ ? shown_->web_contents() : nullptr;
  ui::TextInputClient* client = page ? host()->GetInputMethod()->GetTextInputClient() : nullptr;
  switch (command.kind) {
    case VS_DO_RESIZE:
      browser.SetWindowSize(gfx::Size(command.a, command.b), command.c / 100.f);
      break;
    case VS_DO_TOUCH:
      Touch(command);
      break;
    case VS_DO_KEY:
      GiveFocus();
      Key(command);
      break;
    case VS_DO_TEXT:
      GiveFocus();
      if (client) {
        client->InsertText(wide, ui::TextInputClient::InsertTextCursorBehavior::kMoveCursorAfterText);
      }
      break;
    case VS_DO_FIELD:
      GiveFocus();
      if (page) {
        page->SelectAll();
      }
      if (client) {
        client->InsertText(wide, ui::TextInputClient::InsertTextCursorBehavior::kMoveCursorAfterText);
      }
      break;
    case VS_DO_COMPOSE:
      if (client && text.empty()) {
        client->ClearCompositionText();
      } else if (client) {
        ui::CompositionText composition;
        composition.text = wide;
        composition.selection = gfx::Range(composition.text.size());
        client->SetCompositionText(composition);
      }
      break;
    case VS_DO_LOAD:
      browser.CancelEditing();
      browser.NavigateToText(wide);
      break;
    case VS_DO_GO:
      if (command.a == 2 && shown_) {
        shown_->ReloadBypassingCache();
      } else if (command.a == 0) {
        browser.ReloadOrStop();
      } else {
        command.a < 0 ? browser.GoBack() : browser.GoForward();
      }
      break;
    case VS_DO_STOP:
      if (shown_) {
        shown_->Stop();
      }
      break;
    case VS_DO_TAB_NEW:
      text.empty() ? browser.NewTab() : browser.OpenInNewTabAndSelect(text);
      break;
    case VS_DO_TAB_SELECT:
    case VS_DO_TAB_CLOSE:
      // (By its place, from 1 on.)
      if (command.a > 0 && command.a <= static_cast<int>(browser.tabs().size())) {
        venetium::Tab* tab = browser.tabs()[command.a - 1].get();
        command.kind == VS_DO_TAB_SELECT ? browser.SelectTab(tab) : browser.CloseTab(tab);
      }
      break;
    case VS_DO_VISIBLE:
      browser.SetVisible(command.a);
      break;
    case VS_DO_ZOOM:
      if (page) {
        page->SetPageScale(command.a / 100.f);
      }
      break;
    case VS_DO_EDITED:
      if (root.field()) {
        root.field()->Edited(wide, command.a, command.b);
      }
      break;
    case VS_DO_EDIT_CHOSEN:
      if (root.field()) {
        root.field()->ChosenByKeys(command.a, command.b);
      }
      break;
    case VS_DO_EDIT_ENTER:
      if (root.field()) {
        root.field()->Entered();
      }
      break;
    case VS_DO_EDIT_END:
      if (root.field()) {
        root.field()->Ended();
      }
      break;
    case VS_DO_KEYBOARD:
      root.SetKeyboard(command.a);
      break;
    case VS_DO_BACK:
      browser.Back();
      break;
    case VS_DO_UI:
      browser.Do(text);
      break;
    case VS_DO_SCRIPT:
      if (page) {
        page->GetPrimaryMainFrame()->ExecuteJavaScriptForTests(
            wide, base::BindOnce([](base::Value value) { LOG(WARNING) << "script: " << value; }), 1);
      }
      break;
    case VS_DO_MEMORY:
      TellMemory();
      break;
    case VS_DO_QUIT:
      browser.Exit();
      break;
    default:
      break;
  }
}

}  // namespace

struct ShellPlatformDelegate::ShellData {
  gfx::NativeWindow window;
};

struct ShellPlatformDelegate::PlatformData {
  std::unique_ptr<ShellPlatformDataAura> aura;
};

ShellPlatformDelegate::ShellPlatformDelegate() = default;
ShellPlatformDelegate::~ShellPlatformDelegate() = default;

ShellPlatformDataAura* ShellPlatformDelegate::GetShellPlatformDataAura() {
  return platform_->aura.get();
}

void ShellPlatformDelegate::Initialize(const gfx::Size& default_window_size) {
  if (base::CommandLine::ForCurrentProcess()->HasSwitch("vs-heap")) {
    venetium::Heap::Get().Start();
  }
  platform_ = std::make_unique<PlatformData>();
  platform_->aura = std::make_unique<ShellPlatformDataAura>(default_window_size);
  platform_->aura->ShowWindow();
  Window::Get().Start(platform_->aura.get());
}

void ShellPlatformDelegate::CreatePlatformWindow(Shell* shell, const gfx::Size& initial_size) {
  shell_data_map_[shell].window = platform_->aura->host()->window();
}

gfx::NativeWindow ShellPlatformDelegate::GetNativeWindow(Shell* shell) {
  return shell_data_map_[shell].window;
}

void ShellPlatformDelegate::CleanUp(Shell* shell) {
  Window::Get().Forget(shell);
  venetium::Browser::Get().RemoveShell(shell);
  shell_data_map_.erase(shell);
}

void ShellPlatformDelegate::SetContents(Shell* shell) {
  venetium::Browser::Get().AddShell(shell);
}

void ShellPlatformDelegate::ResizeWebContent(Shell* shell, const gfx::Size& content_size) {
  shell->web_contents()->GetRenderWidgetHostView()->SetSize(content_size);
}

void ShellPlatformDelegate::EnableUIControl(Shell* shell, UIControl control, bool is_enabled) {}

void ShellPlatformDelegate::SetAddressBarURL(Shell* shell, const GURL& url) {
  venetium::Browser::Get().UpdateShell(shell);
}

void ShellPlatformDelegate::SetIsLoading(Shell* shell, bool loading) {
  venetium::Browser::Get().UpdateShell(shell);
}

void ShellPlatformDelegate::SetTitle(Shell* shell, const std::u16string& title) {
  venetium::Browser::Get().UpdateShell(shell);
}

void ShellPlatformDelegate::MainFrameCreated(Shell* shell, RenderFrameHost* main_frame) {}

// (Shell deletes what it is given; the one there is stays.)
class DialogsOfShell : public JavaScriptDialogManager {
 public:
  void RunJavaScriptDialog(WebContents* web_contents, RenderFrameHost* frame, JavaScriptDialogType type,
                           const std::u16string& message, const std::u16string& prompt,
                           DialogClosedCallback callback, bool* did_suppress_message) override {
    Dialogs::Get().RunJavaScriptDialog(web_contents, frame, type, message, prompt, std::move(callback),
                                       did_suppress_message);
  }
  void RunBeforeUnloadDialog(WebContents* web_contents, RenderFrameHost* frame, bool is_reload,
                             DialogClosedCallback callback) override {
    Dialogs::Get().RunBeforeUnloadDialog(web_contents, frame, is_reload, std::move(callback));
  }
  bool HandleJavaScriptDialog(WebContents* web_contents, bool accept, const std::u16string* prompt) override {
    return Dialogs::Get().HandleJavaScriptDialog(web_contents, accept, prompt);
  }
  void CancelDialogs(WebContents* web_contents, bool reset_state) override {
    Dialogs::Get().CancelDialogs(web_contents, reset_state);
  }
};

std::unique_ptr<JavaScriptDialogManager> ShellPlatformDelegate::CreateJavaScriptDialogManager(Shell* shell) {
  return std::make_unique<DialogsOfShell>();
}

void ShellPlatformDelegate::FindReply(Shell* shell, int number_of_matches, int active_match_ordinal) {
  venetium::Browser::Get().FindReply(shell, number_of_matches, active_match_ordinal);
}

bool ShellPlatformDelegate::DestroyShell(Shell* shell) {
  return false;  // Shell destroys itself.
}

}  // namespace content
