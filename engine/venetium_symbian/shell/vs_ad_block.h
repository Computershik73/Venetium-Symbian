// Copyright 2026 The Venetium-symbian Authors. GPL-3.0 (see LICENSE).
#ifndef VENETIUM_SYMBIAN_SHELL_VS_AD_BLOCK_H_
#define VENETIUM_SYMBIAN_SHELL_VS_AD_BLOCK_H_

#include <string>
#include <vector>

namespace content {
class NavigationThrottleRegistry;
class RenderFrame;
}  // namespace content

namespace venetium {

// On from the start.
void SetAdBlockEnabled(bool enabled);
// Hosts, without "www.", that it is off for.
void SetAdsAllowedSites(std::vector<std::string> sites);
// How many loads it kept from the pages since the start.
int AdsBlocked();
// The page's side: the filter on each document of this frame.
void CreateAdBlockAgent(content::RenderFrame* render_frame);
// The browser's: frames that are ads.
void AddAdBlockThrottle(content::NavigationThrottleRegistry& registry);

}  // namespace venetium

#endif  // VENETIUM_SYMBIAN_SHELL_VS_AD_BLOCK_H_
