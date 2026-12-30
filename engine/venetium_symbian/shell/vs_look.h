// Copyright 2026 The Venetium-symbian Authors. GPL-3.0 (see LICENSE).
//
// The look of Venetium for iOS, which is Chrome's for iOS in the days of iOS 6:
// its icons on a grid of 24 points, its colours, light and dark, and its bars,
// boxes and cards (that port's vi_icons.mm and vi_look.mm).
#ifndef VENETIUM_SYMBIAN_SHELL_VS_LOOK_H_
#define VENETIUM_SYMBIAN_SHELL_VS_LOOK_H_

#include "venetium_symbian/shell/vs_ui.h"

namespace venetium {

enum class Icon {
  kBack,
  kForward,
  kReload,
  kClose,
  kHome,
  kPlus,
  kMenu,
  kLock,
  kInfo,
  kSearch,
  kStar,
  kStarFilled,
  kShare,
  kUp,
  kDown,
  kGlobe,
  kClock,
  kTrash,
  kGrid,
  kCheck,
};

struct Palette {
  bool dark;
  // The window's ground, and the toolbar: a light line, its ground, the dark line at the page.
  SkColor frame, bar_line, bar_top, bar_bottom, bar_edge;
  SkColor field, field_bottom, field_edge_top, field_edge;
  // |icon_light|: the line of light below an icon in a bar.
  SkColor icon, disabled_icon, icon_light, field_icon, lock;
  SkColor text, secondary_text, placeholder, accent, divider;
  // The new tab page's.
  SkColor page, tile_edge, tile, tile_bottom, page_bar, page_bar_edge, chosen;
  SkColor link, ground, menu, menu_edge, highlight;
  // The cards of the tabs.
  SkColor card_line, card_top, card_bottom;
};
// The one the settings ask for.
const Palette& Colors();
void SetDark(bool dark);

constexpr float kToolbarHeight = 44;
constexpr float kFieldHeight = 30;
constexpr float kCardTitleHeight = 32;

// |icon| so many points large in the middle of |box|, with a line of |light| below
// it where that is not clear.
void DrawIcon(Painter& painter, Icon icon, float size, SkColor color, const gfx::Rect& box, SkColor light = 0);
// Two tabs, one behind the other, and how many there are (":D" for a hundred).
void DrawTabCount(Painter& painter, int count, SkColor color, const gfx::Rect& box, SkColor light = 0);
// Venetium's own mark (a page's core in a ring).
void DrawLogo(Painter& painter, const gfx::Rect& box);

void DrawToolbar(Painter& painter, const gfx::Rect& box, bool at_bottom);
void DrawField(Painter& painter, const gfx::Rect& box);
void DrawPressed(Painter& painter, const gfx::Rect& box);
void DrawTile(Painter& painter, const gfx::Rect& box, bool empty);
void DrawCardHead(Painter& painter, const gfx::Rect& box);
void DrawStack(Painter& painter, const gfx::Rect& box);
void DrawCard(Painter& painter, const gfx::Rect& box);
void DrawCardTitle(Painter& painter, const gfx::Rect& box);
void DrawCardShadow(Painter& painter, const gfx::Rect& box);
// A box of the field's kind: its edge darker above than below.
void DrawBox(Painter& painter, const gfx::Rect& box, float radius, SkColor edge_top, SkColor edge_bottom, SkColor top,
             SkColor bottom);
// Of a list on iOS 6.
void DrawSwitch(Painter& painter, const gfx::Rect& box, bool on);
gfx::Size SwitchSize();

}  // namespace venetium

#endif  // VENETIUM_SYMBIAN_SHELL_VS_LOOK_H_
