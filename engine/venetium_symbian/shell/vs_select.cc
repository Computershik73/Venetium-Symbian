// Copyright 2026 The Venetium-symbian Authors. GPL-3.0 (see LICENSE).
//
// Blink's own list for a <select> is a window of its own, which this shell has not: it
// was not to be seen at all. So it is the interface's, as on Android and iOS.

#include "venetium_symbian/shell/vs_select.h"

#include <memory>
#include <optional>
#include <utility>

#include "base/functional/bind.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "venetium_symbian/shell/vs_browser.h"

namespace venetium {

void ShowSelect(mojo::PendingRemote<blink::mojom::PopupMenuClient> client, const gfx::Rect& bounds, int selected,
                std::vector<blink::mojom::MenuItemPtr> items, bool several) {
  using blink::mojom::MenuItem;
  auto page = std::make_shared<mojo::Remote<blink::mojom::PopupMenuClient>>(std::move(client));
  std::vector<Browser::Choice> choices;
  for (size_t i = 0; i < items.size(); ++i) {
    Browser::Choice choice;
    // (Blink sets what is within a group off by spaces.)
    const std::string label = items[i]->label.value_or(std::string());
    choice.within = label.starts_with("    ");
    base::TrimWhitespace(base::UTF8ToUTF16(label), base::TRIM_ALL, &choice.title);
    choice.heading = items[i]->type == MenuItem::Type::kGroup;
    choice.line = items[i]->type == MenuItem::Type::kSeparator;
    choice.enabled = items[i]->enabled;
    choice.chosen = !choice.heading && !choice.line && (several ? items[i]->checked : static_cast<int>(i) == selected);
    choices.push_back(std::move(choice));
  }
  const gfx::Point origin = Root::Get().page().origin();
  const int number = Browser::Get().ShowChoices(bounds + origin.OffsetFromOrigin(), std::move(choices), several,
                                                [page](std::optional<std::vector<int>> which) {
                                                  if (!page->is_connected()) {
                                                    return;
                                                  }
                                                  which ? (*page)->DidAcceptIndices(*which) : (*page)->DidCancel();
                                                });
  // (The page went away, or took its list back.)
  page->set_disconnect_handler(base::BindOnce([](int number) { Browser::Get().HideContextMenu(number); }, number));
}

}  // namespace venetium
