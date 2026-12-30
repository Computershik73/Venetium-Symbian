// Copyright 2026 The Venetium-symbian Authors. GPL-3.0 (see LICENSE).
//
// What the settings let pages do, where the engine asks (shell_content_browser_client.cc).
#ifndef VENETIUM_SYMBIAN_SHELL_VS_SITE_SETTINGS_H_
#define VENETIUM_SYMBIAN_SHELL_VS_SITE_SETTINGS_H_

namespace blink::web_pref {
struct WebPreferences;
}  // namespace blink::web_pref

namespace venetium {

void OverrideWebPreferences(blink::web_pref::WebPreferences* prefs);

// Whether a page may open a window (a tab); a blocked one is said in a notice.
bool CanCreateWindow(bool user_gesture);

}  // namespace venetium

#endif  // VENETIUM_SYMBIAN_SHELL_VS_SITE_SETTINGS_H_
