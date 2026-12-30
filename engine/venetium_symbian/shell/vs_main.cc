// Copyright 2026 The Venetium-symbian Authors. GPL-3.0 (see LICENSE).
//
// The engine's main(): content_shell's, with the switches that make Chromium one
// process on a phone with one core of an ARM11 and 256 MB of memory.

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <vs_host.h>

#include <memory>
#include <string>
#include <vector>

#include "base/metrics/record_histogram_checker.h"
#include "base/metrics/statistics_recorder.h"
#include "content/public/app/content_main.h"
#include "content/shell/app/shell_main_delegate.h"

extern "C" long vs_syscall(long n, long a, long b, long c, long d, long e, long f);

namespace {

// What no page here needs, or what costs memory all the time.
// (MemoryCacheStrongReference: up to 15 MB of the files of pages left.
// PartitionAllocUseDenserDistribution: twice as many sizes of blocks, each with
// pages of its own that are partly empty. Both and the next as in Venetium-iOS.)
#define VS_DISABLED_FEATURES                                                 \
  "MemoryCacheStrongReference,PartitionAllocUseDenserDistribution,"          \
  "NavigationPredictor,PrivacySandboxAdsAPIsM1Override,Fledge,"              \
  "UpdatedDeviceMemoryLimitsFor2026,PartitionAllocSchedulerLoopQuarantine,"  \
  "BackForwardCache,SpareRendererForSitePerProcess,"                         \
  "InterestGroupStorage,BrowsingTopics,SharedStorageAPI,"                    \
  "ConversionMeasurement,PrivateAggregationApi,FencedFrames,DIPS,"           \
  "WebRtcHideLocalIpsWithMdns,MediaRouter,Prerender2,"                       \
  "CompressParkableStrings,PartialLowEndModeOnMidRangeDevices"
#define VS_ENABLED_FEATURES                                                  \
  "OverlayScrollbar,NetworkServiceInProcess2,StreamlineRendererInit,"        \
  "DeferSpeculativeRFHCreation,IgnoreDuplicateNavs:duplicate_nav_threshold/3s," \
  "AvoidUnnecessaryForcedLayoutMeasurements,ReduceSubresourceResponseStartedIPC," \
  "V8MemoryPoolReleaseOnMallocFailures,OneMemoryConsumerForResources,"       \
  "V8LateCodeCache,LowPriorityAsyncScriptExecution,"                         \
  "Canvas2DReclaimUnusedResources,IgnoreMemoryPressureForSslClientSessionCache"

std::string g_home;

unsigned MemoryMB() {
  VsMemory memory = {};
  vs_syscall(VS_SYS_memory, reinterpret_cast<long>(&memory), 0, 0, 0, 0, 0);
  return memory.total >> 20;
}

// Where fonts are: the phone's own, and those a user puts beside Venetium. (On a
// PC, for trying things, the system's.)
// (Every name ends as sans-serif, and that is told of last, as each rule is looked at
// only once. Without it a name nobody knows was the first font there is.
//   Open: an E7 reads its Chinese font, 2.5 MB, at each start; not known for what.)
void WriteFontsFile() {
  static const char kFonts[] = R"(<?xml version="1.0"?>
<!DOCTYPE fontconfig SYSTEM "fonts.dtd">
<fontconfig>
<dir>/fonts</dir><dir>/z/resource/fonts</dir><dir>/c/resource/fonts</dir><dir>/e/resource/fonts</dir><dir>/usr/share/fonts</dir>
<cachedir>/profile/fonts</cachedir>
<alias><family>Arial</family><accept><family>sans-serif</family></accept></alias>
<alias><family>Helvetica</family><accept><family>sans-serif</family></accept></alias>
<alias><family>Roboto</family><accept><family>sans-serif</family></accept></alias>
<alias><family>serif</family><accept><family>Times New Roman</family><family>DejaVu Serif</family><family>sans-serif</family></accept></alias>
<alias><family>monospace</family><accept><family>DejaVu Sans Mono</family><family>Courier New</family><family>sans-serif</family></accept></alias>
<match target="pattern"><edit name="family" mode="append_last" binding="weak"><string>sans-serif</string></edit></match>
<alias><family>sans-serif</family><prefer><family>Nokia Pure Text</family><family>Nokia Sans S60</family><family>Nokia Sans</family><family>Series 60 Sans</family><family>Roboto</family><family>DejaVu Sans</family></prefer></alias>
<config><rescan><int>0</int></rescan></config>
</fontconfig>
)";
  std::string fonts = kFonts;
  fonts.insert(fonts.find("/profile/fonts"), g_home);
  mkdir((g_home + "/profile/fonts").c_str(), 0755);
  if (FILE* file = fopen((g_home + "/profile/fonts.conf").c_str(), "w")) {
    fwrite(fonts.data(), 1, fonts.size(), file);
    fclose(file);
  }
  setenv("FONTCONFIG_FILE", (g_home + "/profile/fonts.conf").c_str(), 1);
}

// Chromium counts thousands of things about itself for its makers. Nobody asks
// here: what is refused so costs a look at a pointer.
class NoHistograms : public base::RecordHistogramChecker {
 public:
  bool ShouldRecord(uint32_t) const override { return false; }
};

}  // namespace

int main(int argc, char** argv) {
  // (On a PC "/" is not Venetium's own: VENETIUM_HOME says where it may write.)
  if (const char* home = getenv("VENETIUM_HOME")) {
    g_home = home;
  }
  mkdir("/tmp", 0755);
  mkdir((g_home + "/profile").c_str(), 0755);
  WriteFontsFile();
  const bool little = MemoryMB() <= 300;  // N8, E7, C7: 256 MB

  static const char* const kSwitches[] = {
      // One process, everything in threads of it.
      "--single-process",
      "--in-process-gpu",
      "--no-sandbox",
      "--no-zygote",
      "--disable-dev-shm-usage",
      "--disable-kill-after-bad-ipc",
      "--disable-breakpad",
      "--disable-crash-reporter",
      // Drawn by the processor.
      "--ozone-platform=headless",
      "--disable-gpu",
      "--disable-gpu-compositing",
      "--disable-gpu-shader-disk-cache",
      "--num-raster-threads=1",
      "--disable-lcd-text",
      // 13 of an E7's screens. (Chromium would take a quarter of the RAM.) A
      // tile is as wide as the screen: of two of 256 the second was half empty.
      "--force-gpu-mem-available-mb=12",
      "--default-tile-width=384",
      "--max-untiled-layer-height=256",
      // (Not --enable-low-end-device-mode: Chromium sees by itself that it is one,
      // and with that switch it counts memory that is not there.)
      "--disable-back-forward-cache",
      "--disable-software-rasterizer",
      // A phone.
      "--touch-events=enabled",
      "--enable-viewport",
      "--autoplay-policy=user-gesture-required",
      "--disable-features=" VS_DISABLED_FEATURES,
      "--enable-features=" VS_ENABLED_FEATURES,
      "--disable-quic",
      // As the iOS port has it for an A4: a dozen ornaments at most, drawn
      // 10 times a second (painted anew: 4), and no glass.
      "--vi-most-ornaments=12",
      "--vi-ornament-pauses=100,250",
      "--vi-backdrop-filter=0",
      "--disable-background-networking",
      "--disable-component-update",
      "--no-default-browser-check",
      "--no-first-run",
      "--content-shell-host-window-size=360x640",
      "--enable-logging=stderr",
      "--log-level=1",
  };
  std::vector<const char*> args;
  args.push_back(argc ? argv[0] : "venetium");
  for (const char* sw : kSwitches) {
    args.push_back(sw);
  }
  // V8: no concurrency (there is one core), a small young generation. An E7 has
  // 130 MB free and pages out the rest (its swap is 260 MB), so a heap may be
  // larger than what fits, but not by much: a collection touches all of it.
  static std::string js_flags =
      std::string("--js-flags=--single-threaded-gc --max-lazy --stack-size=440"
                  " --no-concurrent-sparkplug --max-semi-space-size=1"
                  // (While a finger is on the screen V8 puts collections off and
                  // may take 32 MB instead: a quarter of an E7's memory in two
                  // swipes on Dzen, and the page waits for the flash.)
                  " --fixed-margin-for-input-handling=4"
                  " --max-large-page-pool-size=2 --memory-pool-timeout=2"
                  " --min-semi-space-size=1 --max-old-space-size=") +
      (little ? "80" : "160");
  args.push_back(js_flags.c_str());
  // (On a phone this is where it would be anyway. On a PC engines that run side by
  // side had one folder for all, and spoilt each other's cache.)
  static std::string data_path =
      "--user-data-dir=" + g_home + "/.config/content_shell";
  args.push_back(data_path.c_str());
  if (little) {
    args.push_back("--disk-cache-size=16777216");
    args.push_back("--mse-video-buffer-size-limit-mb=4");
    args.push_back("--mse-audio-buffer-size-limit-mb=1");
  }
  // What the settings have for the engine (vs_store.h): "jitless", and "flags", a
  // switch a line.
  const std::string profile = g_home + "/profile/";
  if (access((profile + "jitless").c_str(), F_OK) == 0) {
    js_flags += " --jitless";
    for (const char*& arg : args) {
      if (!strncmp(arg, "--js-flags=", 11)) {
        arg = js_flags.c_str();
      }
    }
  }
  static char flags[4096];
  if (FILE* file = fopen((profile + "flags").c_str(), "r")) {
    flags[fread(flags, 1, sizeof flags - 1, file)] = 0;
    fclose(file);
    for (char* flag = strtok(flags, "\r\n"); flag; flag = strtok(nullptr, "\r\n")) {
      if (flag[0] == '-') {
        args.push_back(flag);
      }
    }
  }
  // The program's own, last: they win. A page among them is for a tab: the first
  // window is never seen (vs_browser.h).
  static std::string open;
  for (int i = 1; i < argc; i++) {
    if (argv[i][0] == '-') {
      args.push_back(argv[i]);
    } else {
      open = std::string("--vs-open=") + argv[i];
      args.push_back(open.c_str());
    }
  }
  args.push_back("about:blank");

  base::StatisticsRecorder::SetRecordChecker(std::make_unique<NoHistograms>());

  content::ShellMainDelegate delegate;
  content::ContentMainParams params(&delegate);
  args.push_back(nullptr);
  params.argc = args.size() - 1;
  params.argv = args.data();
  const int result = content::ContentMain(std::move(params));
  exit(result);
}
