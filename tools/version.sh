# Copyright 2026 The Venetium-symbian Authors. GPL-3.0 (see LICENSE).
# Venetium's version, made as venetium-w10m's and Venetium-iOS's are:
# 150.<build>.<patch>.<number>, Chromium's own (150.0.7871.222) and a number that
# goes up by one with each package (app/venetium/build-number.txt) and never back.
# To be sourced after env.sh: vs_version next|same sets
#   VERSION   what the browser, its releases and its updates have: 150.7871.222.7
#   PACKAGE   the same for Symbian, whose packages have three numbers, of at most
#             127, 99 and 32767: 15,0,7 (Chromium 151's are 15,1,...)
# and writes the first into out/build/venetium_version.h for app/venetium.
vs_version() {
  local counter="$VS_ROOT/app/venetium/build-number.txt" chrome="$VS_SRC/chrome/VERSION" number major build patch
  number="$(tr -cd '0-9' < "$counter" 2> /dev/null || true)"; number="${number:-0}"
  if [ "$1" = next ]; then number=$((number + 1)); echo "$number" > "$counter"; fi
  major="$(sed -n 's/^MAJOR=//p' "$chrome")"; build="$(sed -n 's/^BUILD=//p' "$chrome")"; patch="$(sed -n 's/^PATCH=//p' "$chrome")"
  VERSION="$major.$build.$patch.$number"
  PACKAGE="$((major / 10)),$((major % 10)),$number"
  [[ "$VERSION" =~ ^[0-9]+\.[0-9]+\.[0-9]+\.[0-9]+$ ]] && [ "$number" -le 32767 ] || { echo "no version: $VERSION"; return 1; }
  mkdir -p "$VS_ROOT/out/build"
  printf '// Made by tools/version.sh.\n#define VS_VERSION_TEXT "%s"\n' "$VERSION" > "$VS_ROOT/out/build/venetium_version.h"
}
