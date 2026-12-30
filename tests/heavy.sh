#!/bin/bash
# Copyright 2026 The Venetium-symbian Authors. GPL-3.0 (see LICENSE).
# Compares engines on tests/pages/heavy.html under qemu-arm:
#   heavy.sh ENGINE...      (ROUNDS=5: the least time of so many is told, in ms)
# qemu knows no caches and no disk: it tells how much work the code is, and the
# phone's own time has to be measured on the phone.
source "$(dirname "$0")/../tools/env.sh"
S="$(mktemp)"; trap 'rm -f "$S"' EXIT
n=${ROUNDS:-5}; declare -A best; kinds="script parse layout style dom"
for ((r = 0; r < n; r++)); do
  i=0
  for e in "$@"; do
    i=$((i + 1)); port=$((18110 + i))
    printf 'loaded 20000\nload http://127.0.0.1:%s/heavy.html\nloaded 60000\nidle 6000\nquit\n' $port > "$S.$i"
    VS_ENGINE="$e" VS_NAME=heavy$i VS_PORT=$port VS_TIME=90 bash "$(dirname "$0")/pages.sh" own "$S.$i" > /dev/null 2>&1 &
  done; wait
  for ((j = 1; j <= i; j++)); do for k in $kinds; do
    t=$(grep -aoE "PAGE heavy $k: [0-9]+" "$VS_WORK/pages/heavy$j/log" | grep -oE '[0-9]+$')
    [ -n "$t" ] || { echo "engine $j, round $r: no '$k'" >&2; continue; }
    [ -z "${best[$j.$k]}" ] || [ "$t" -lt "${best[$j.$k]}" ] && best[$j.$k]=$t
  done; done
done
rm -f "$S".*
printf '%-9s' kind; for e in "$@"; do printf '%14s' "$(basename "$(dirname "$e")")"; done; echo
for k in $kinds; do printf '%-9s' $k; for ((j = 1; j <= $#; j++)); do printf '%14s' "${best[$j.$k]:--}"; done; echo; done
