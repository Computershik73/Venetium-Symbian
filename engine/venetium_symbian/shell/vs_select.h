// Copyright 2026 The Venetium-symbian Authors. GPL-3.0 (see LICENSE).
#ifndef VENETIUM_SYMBIAN_SHELL_VS_SELECT_H_
#define VENETIUM_SYMBIAN_SHELL_VS_SELECT_H_

#include <vector>

#include "mojo/public/cpp/bindings/pending_remote.h"
#include "third_party/blink/public/mojom/choosers/popup_menu.mojom.h"
#include "ui/gfx/geometry/rect.h"

namespace venetium {

// A page's <select> was touched: its list, by the interface (content's
// RenderFrameHostImpl::ShowPopupMenu). |bounds|: its place in the page.
void ShowSelect(mojo::PendingRemote<blink::mojom::PopupMenuClient> client, const gfx::Rect& bounds, int selected,
                std::vector<blink::mojom::MenuItemPtr> items, bool several);

}  // namespace venetium

#endif  // VENETIUM_SYMBIAN_SHELL_VS_SELECT_H_
