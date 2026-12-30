#!/bin/bash
# Copyright 2026 The Venetium-symbian Authors. GPL-3.0 (see LICENSE).
# The interface under qemu-arm: every screen of it once, as pictures in
# ~/vs/ui/PART/*.png. ui.sh [PART...]: all of them side by side, each an engine of
# its own (a minute). Run inside tools/vs, after the engine's build.
source "$(dirname "$0")/../tools/env.sh"
A=http://127.0.0.1:18097
part_page() { cat <<END
idle 1200
shot 1-ntp
ui menu
idle 600
shot 2-ntp-menu
back
load $A/first.html
loaded 60000
idle 1200
shot 3-page
tap 292 26
idle 600
shot 4-page-menu
swipe 180 500 180 200 200
idle 500
shot 5-menu-end
back
ui bookmark
idle 400
shot 6-notice
hold 100 $LINK
idle 800
shot 7-link-menu
back
idle 300
new $A/second.html
loaded 60000
idle 1500
ui tabs
idle 1500
shot 8-tabs
swipe 100 470 340 470 250
idle 800
shot 9-tab-thrown
tap 60 26
idle 1000
shot 10-new-tab
END
}
part_address() { cat <<END
load $A/first.html
loaded 60000
idle 800
tap 150 26
idle 500
keyboard 260
idle 700
shot 1-address
clear
type ya
idle 700
shot 2-typed
type .ru/
idle 500
shot 3-address-typed
clear
type 127.0.0.1:18097/second.html
enter
keyboard 0
loaded 60000
idle 1000
shot 4-gone-there
ui find
idle 300
keyboard 260
type Строка
idle 1500
shot 5-find
tap 293 26
idle 800
shot 6-find-next
tap 333 26
keyboard 0
idle 800
shot 7-find-closed
script alert('A word from the page: ' + location.host)
idle 900
shot 8-alert
tap 180 365
idle 400
script setTimeout(()=>{document.title = prompt('Your name?', 'nobody') + ''}, 10)
idle 900
shot 9-prompt
back
load $A/first.html
loaded 60000
idle 800
tap 90 340
idle 700
keyboard 308
idle 700
shot 10-page-field
type Мир и
type  труд
idle 700
shot 11-page-typed
back
keyboard 0
idle 500
load http://nowhere.test/
loaded 60000
idle 1500
shot 12-error
END
}
part_settings() { cat <<END
idle 800
ui settings
idle 800
shot 1-settings
swipe 180 560 180 80 300
idle 2500
shot 2-settings-middle
swipe 180 560 180 80 200
idle 2500
shot 3-settings-end
back
ui settings
idle 400
tap 180 126
idle 600
shot 4-engines
back
tap 180 178
idle 600
shot 5-home
tap 100 200
idle 400
keyboard 260
type example.org
idle 400
shot 6-home-typed
enter
keyboard 0
back
tap 180 230
idle 600
shot 7-languages
back
back
ui about
idle 600
shot 8-about
swipe 180 560 180 80 200
idle 2000
shot 9-about-end
back
ui cleardata
idle 500
shot 10-clear
back
ui log
idle 600
shot 11-log
END
}
part_lists() { cat <<END
idle 800
ui history
idle 800
shot 1-history
swipe 300 200 120 200 200
idle 500
shot 2-delete
tap 320 200
idle 500
shot 3-deleted
tap 325 26
idle 500
shot 4-clear-asked
back
back
ui bookmarks
idle 500
shot 5-bookmarks
back
ui recent
idle 500
shot 6-recent
back
ui panel:1
idle 500
shot 7-panel-bookmarks
ui panel:2
idle 500
shot 8-panel-history
ui panel:0
hold 100 120
idle 500
shot 9-tile-menu
back
resize 640 360
idle 1000
shot 10-ntp-sideways
ui menu
idle 500
shot 11-menu-sideways
END
}
part_dark() { cat <<END
ui dark
idle 1000
shot 1-ntp
ui menu
idle 500
shot 2-menu
back
load $A/first.html
loaded 60000
idle 800
shot 3-page
ui tabs
idle 1200
shot 4-tabs
back
ui settings
idle 600
shot 5-settings
back
ui bottom
idle 600
shot 6-bottom
ui menu
idle 500
shot 7-bottom-menu
back
ui address
idle 300
keyboard 260
type ya
idle 700
shot 8-bottom-typed
ui cancel
keyboard 0
resize 640 360
idle 1500
shot 9-bottom-sideways
ui top
ui light
ui hide
resize 360 640
load $A/feed.html
loaded 60000
idle 1000
swipe 180 560 180 160 500
idle 1500
shot 10-slid-away
swipe 180 200 180 420 400
idle 1500
shot 11-slid-back
END
}
run() {
  local D="$VS_WORK/ui/$1"; rm -rf "$D"; mkdir -p "$D/home/profile"
  local now=$(date +%s) d=86400
  { for l in "$A/first.html	0	5	The first page" "https://ya.test/	100	9	Яндекс — быстрый поиск" "https://ru.wiki.test/wiki/Chromium	900	7	Chromium — Википедия" \
      "https://habr.test/ru/articles/	4000	6	Все статьи подряд / Хабр" "https://news.test/	$d	4	Новости дня: всё, что произошло" "https://video.test/	$((d + 50))	3	Видео" \
      "https://sport.test/	$((2 * d))	2	Спорт" "https://a.very.long.address.test/with/a/path?and=a&query=too	$((3 * d))	1	"; do
      IFS=$'\t' read -r url ago count title <<< "$l"; printf '%s\t%s\t%s\t%s\n' "$url" $((now - ago)) "$count" "$title"; done; } > "$D/home/profile/history"
  printf 'https://ya.test/\t%s\t0\tЯндекс\nhttps://ru.wiki.test/\t%s\t0\tВикипедия\n' $now $now > "$D/home/profile/bookmarks"
  printf 'https://closed.test/one\t%s\t0\tЗакрытая вкладка\nhttps://closed.test/two\t%s\t0\tAnother one that was closed\n' $now $now > "$D/home/profile/closed"
  echo "language=${VS_LANGUAGE:-ru}" > "$D/home/profile/settings"
  local LINK=${LINK:-246}
  { echo "wait 1500"; echo "idle 1500"; part_$1; } | sed "s|^shot \(.*\)|shot $D/\1.ppm|" > "$D/script"; echo quit >> "$D/script"
  VENETIUM_HOME="$D/home" VSRUN_KERNEL=own VSRUN_SCRIPT="$D/script" timeout 150 qemu-arm -cpu arm1176 "$VS_WORK/vsrun" "${VS_ENGINE:-$VS_OUT/venetium_engine}" --vs-update-url=http://127.0.0.1:1/none ${VS_FLAGS:-} > "$D/log" 2>&1
  local end=$?
  for f in "$D"/*.ppm; do [ -e "$f" ] && pnmtopng "$f" > "${f%.ppm}.png" 2>/dev/null && rm "$f"; done
  echo "$1: ended with $end, $(ls "$D"/*.png 2>/dev/null | wc -l) of $(grep -c '^shot' "$D/script") pictures"
  grep -aE "FATAL|Check failed|FAULT|vsrun:|Received signal" "$D/log" | head -5
}
(cd "$VS_ROOT/tests/pages"; exec python3 -m http.server 18097 --bind 127.0.0.1 > /dev/null 2>&1) & W=$!
trap 'kill $W' EXIT
for p in ${@:-page address settings lists dark}; do run $p & P="$P $!"; done
wait $P
