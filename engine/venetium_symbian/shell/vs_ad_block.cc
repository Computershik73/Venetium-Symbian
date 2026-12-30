// Copyright 2026 The Venetium-iOS and Venetium-symbian Authors. GPL-3.0 (see LICENSE).
//
// The ad and tracker blocker of Venetium for iOS (its engine/venetium_ios/shell/
// vi_ad_block.cc, which tells how it works), with the lists in the engine's
// image: a phone reads the pages of them it needs, and drops them again.

#include "venetium_symbian/shell/vs_ad_block.h"

#include <algorithm>
#include <atomic>
#include <memory>
#include <string>
#include <string_view>
#include <vector>
#include <utility>
#include <vector>

#include "base/compiler_specific.h"
#include "base/functional/callback_helpers.h"
#include "base/logging.h"
#include "base/no_destructor.h"
#include "base/synchronization/lock.h"
#include "components/subresource_filter/content/renderer/web_document_subresource_filter_impl.h"
#include "components/subresource_filter/core/common/first_party_origin.h"
#include "components/subresource_filter/core/common/indexed_ruleset.h"
#include "components/subresource_filter/core/common/load_policy.h"
#include "components/subresource_filter/core/common/memory_mapped_ruleset.h"
#include "components/subresource_filter/core/mojom/subresource_filter.mojom.h"
#include "components/url_pattern_index/proto/rules.pb.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/navigation_throttle.h"
#include "content/public/browser/navigation_throttle_registry.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/renderer/render_frame.h"
#include "content/public/renderer/render_frame_observer.h"
#include "third_party/blink/public/platform/web_security_origin.h"
#include "third_party/blink/public/platform/web_url.h"
#include "third_party/blink/public/web/web_document_loader.h"
#include "third_party/blink/public/web/web_frame.h"
#include "third_party/blink/public/web/web_local_frame.h"
#include "url/gurl.h"
#include "url/origin.h"

extern "C" const uint8_t vs_filters[];
extern "C" const uint8_t vs_filters_end[];

namespace venetium {

namespace {

using subresource_filter::MemoryMappedRuleset;

// Written by the browser's thread, read by the page's.
std::atomic<bool> g_enabled = true;
std::atomic<int> g_blocked = 0;
base::Lock& GetLock() {
  static base::NoDestructor<base::Lock> lock;
  return *lock;
}
std::vector<std::string>& AllowedSites() {
  static base::NoDestructor<std::vector<std::string>> sites;
  return *sites;
}

base::span<const uint8_t> ListsData() {
  // SAFETY: vs_data.S puts the end right behind the lists.
  return UNSAFE_BUFFERS(
      base::span(vs_filters, static_cast<size_t>(vs_filters_end - vs_filters)));
}

// For the page's thread only: the count of references is not atomic.
scoped_refptr<const MemoryMappedRuleset> Lists() {
  static const base::NoDestructor<scoped_refptr<const MemoryMappedRuleset>>
      lists(ListsData().empty() ? nullptr
                                : MemoryMappedRuleset::CreateOfConstants(
                                      ListsData()));
  return *lists;
}

bool BlocksOn(const GURL& top_url) {
  if (!g_enabled || ListsData().empty() || !top_url.SchemeIsHTTPOrHTTPS()) {
    return false;
  }
  std::string_view host = top_url.host();
  if (host.starts_with("www.")) {
    host.remove_prefix(4);
  }
  base::AutoLock hold(GetLock());
  return std::ranges::find(AllowedSites(), host) == AllowedSites().end();
}

subresource_filter::mojom::ActivationState Blocking() {
  subresource_filter::mojom::ActivationState state;
  state.activation_level = subresource_filter::mojom::ActivationLevel::kEnabled;
  return state;
}

// A document's filter: Chrome's (WebDocumentSubresourceFilterImpl is final),
// which also counts what it blocks, and with --v=1 logs it (each line is a write
// to the phone's flash, and Dzen alone had 6700 of them in two hours).
class Filter : public blink::WebDocumentSubresourceFilter {
 public:
  Filter(url::Origin origin,
         subresource_filter::mojom::ActivationState state,
         scoped_refptr<const MemoryMappedRuleset> ruleset)
      : impl_(std::move(origin), state, std::move(ruleset),
              base::DoNothing()) {}

  LoadPolicy GetLoadPolicy(const blink::WebURL& url,
                           network::mojom::RequestDestination destination,
                           subresource_filter::ScopedRule* out_rule) override {
    LoadPolicy policy = impl_.GetLoadPolicy(url, destination, out_rule);
    if (policy == kDisallow) {
      ++g_blocked;
      VLOG(1) << "ad block: blocked " << GURL(url).spec();
    }
    return policy;
  }
  LoadPolicy GetLoadPolicyForWebSocketConnect(
      const blink::WebURL& url) override {
    return impl_.GetLoadPolicyForWebSocketConnect(url);
  }
  LoadPolicy GetLoadPolicyForWebTransportConnect(
      const blink::WebURL& url) override {
    return impl_.GetLoadPolicyForWebTransportConnect(url);
  }
  void GetDomainSelectors(
      std::vector<std::string_view>& out_selectors) override {
    impl_.GetDomainSelectors(out_selectors);
  }
  bool MaybeHasStyleRule(uint32_t hash) override {
    return impl_.MaybeHasStyleRule(hash);
  }
  void GetSelectorsByClass(
      std::string_view class_name,
      uint32_t hash,
      std::vector<std::string_view>& out_selectors) override {
    impl_.GetSelectorsByClass(class_name, hash, out_selectors);
  }
  void GetSelectorsById(std::string_view id_name,
                        uint32_t hash,
                        std::vector<std::string_view>& out_selectors) override {
    impl_.GetSelectorsById(id_name, hash, out_selectors);
  }
  bool IsDryRun() override { return impl_.IsDryRun(); }
  uint64_t GetRulesetId() const override { return impl_.GetRulesetId(); }
  void ReportDisallowedLoad() override {
    impl_.ReportDisallowedLoad();
  }
  bool ShouldLogToConsole() override { return impl_.ShouldLogToConsole(); }

 private:
  subresource_filter::WebDocumentSubresourceFilterImpl impl_;
};

// Each new document of a frame (as Chrome's SubresourceFilterAgent: before
// its subresources load), with the document's origin for the lists'
// third-party rules.
class Agent : public content::RenderFrameObserver {
 public:
  explicit Agent(content::RenderFrame* render_frame)
      : content::RenderFrameObserver(render_frame) {}

  void DidCreateNewDocument() override {
    blink::WebLocalFrame* frame = render_frame()->GetWebFrame();
    blink::WebDocumentLoader* loader = frame->GetDocumentLoader();
    if (!loader) {
      return;
    }
    url::Origin top = frame->Top()->GetSecurityOrigin();
    if (!BlocksOn(top.GetURL())) {
      return;
    }
    scoped_refptr<const MemoryMappedRuleset> ruleset =
        Lists();
    if (!ruleset) {
      return;
    }
    // The lists' exceptions for a document ($document, $genericblock), as
    // Chrome's activation throttle asks them.
    GURL url(loader->GetUrl());
    url::Origin parent = frame->Parent()
                             ? url::Origin(frame->Parent()->GetSecurityOrigin())
                             : url::Origin();
    subresource_filter::IndexedRulesetMatcher matcher(ruleset->data());
    if (matcher.ShouldDisableFilteringForDocument(
            url, parent, url_pattern_index::proto::ACTIVATION_TYPE_DOCUMENT)) {
      return;
    }
    subresource_filter::mojom::ActivationState state = Blocking();
    state.generic_blocking_rules_disabled =
        matcher.ShouldDisableFilteringForDocument(
            url, parent,
            url_pattern_index::proto::ACTIVATION_TYPE_GENERICBLOCK);
    loader->SetSubresourceFilter(
        new Filter(frame->GetSecurityOrigin(), state, std::move(ruleset)));
  }

  void OnDestruct() override { delete this; }
};

// A frame whose own address the lists match (an ad's iframe): not loaded,
// and its element collapsed.
class Throttle : public content::NavigationThrottle {
 public:
  using content::NavigationThrottle::NavigationThrottle;

  ThrottleCheckResult WillStartRequest() override { return Check(); }
  ThrottleCheckResult WillRedirectRequest() override { return Check(); }
  const char* GetNameForLogging() override { return "VenetiumAdBlock"; }

 private:
  ThrottleCheckResult Check() {
    content::NavigationHandle* handle = navigation_handle();
    content::RenderFrameHost* parent = handle->GetParentFrame();
    if (!parent ||
        !BlocksOn(
            parent->GetMainFrame()->GetLastCommittedURL())) {
      return PROCEED;
    }
    base::span<const uint8_t> data = ListsData();
    if (data.empty()) {
      return PROCEED;
    }
    subresource_filter::IndexedRulesetMatcher matcher(data);
    if (matcher.GetLoadPolicyForResourceLoad(
            handle->GetURL(),
            subresource_filter::FirstPartyOrigin(
                parent->GetLastCommittedOrigin()),
            url_pattern_index::proto::ELEMENT_TYPE_SUBDOCUMENT,
            /*disable_generic_rules=*/false,
            /*out_rule=*/nullptr) != subresource_filter::LoadPolicy::DISALLOW) {
      return PROCEED;
    }
    LOG(INFO) << "ad block: blocked frame " << handle->GetURL().spec();
    return BLOCK_REQUEST_AND_COLLAPSE;
  }
};

}  // namespace

void SetAdBlockEnabled(bool enabled) {
  g_enabled = enabled;
}

void SetAdsAllowedSites(std::vector<std::string> sites) {
  base::AutoLock hold(GetLock());
  AllowedSites() = std::move(sites);
}

int AdsBlocked() {
  return g_blocked;
}

void CreateAdBlockAgent(content::RenderFrame* render_frame) {
  new Agent(render_frame);
}

void AddAdBlockThrottle(content::NavigationThrottleRegistry& registry) {
  if (registry.GetNavigationHandle().IsInMainFrame()) {
    return;
  }
  registry.AddThrottle(std::make_unique<Throttle>(registry));
}

}  // namespace venetium
