#!/bin/bash
# Copyright 2026 The Venetium-symbian Authors. GPL-3.0 (see LICENSE).
# Run inside tools/vs, in ~/vs/src.
R="$(cd "$(dirname "$0")/.." && pwd)"
# records everything changed in the tree into its patch, by place
D=$(cd ~/vs/ov/upper && find . -type f -not -path './out/*' -not -path './.git/*' -not -name icudtl.dat | sed 's#^\./##' | grep -v '__pycache__')
pick() { echo "$D" | grep -E "$1" | while read -r f; do git diff --quiet HEAD -- "$f" 2>/dev/null && git ls-files --error-unmatch "$f" >/dev/null 2>&1 || echo "$f"; done; }
r() { local l; l=$(pick "$2"); [ -z "$l" ] || bash $R/tools/record.sh "$1" $l; }
r 0001-build-for-an-arm1176-with-musl '^(build/|buildtools/)'
r 0002-libraries-without-neon "^(third_party/(opus|libjpeg_turbo|libyuv|libpng|ffmpeg|zlib|webrtc|libvpx|highway|crc32c|pffft|dav1d|snappy|skia|xnnpack|cpuinfo|boringssl|libwebp|libsync|angle|fontconfig|libaom|expat|minigbm|libdrm|tflite|openscreen|libzip|icu/.*gn|ruy|dawn)|third_party/blink/renderer/(platform|modules/webaudio)/BUILD.gn|skia/|media/BUILD.gn)"
r 0003-no-desktop-libraries '^(content/gpu/BUILD.gn|media/gpu/sandbox)'
r 0004-v8-on-symbian '^v8/'
r 0005-memory-given-back-on-symbian '^base/allocator/'
r 0006-content-shell-for-a-phone '^(content/shell/|ui/ozone/|gin/)'
r 0007-base-net-and-ipc-on-musl '^(base/|net/|mojo/|ipc/|sandbox/|crypto/|services/|third_party/(abseil-cpp|perfetto|lss|crashpad))'
r 0008-content-and-blink-on-symbian '^(content/|third_party/blink/|cc/|components/|media/|ui/|gpu/|device/)'
