#!/bin/bash
# Copyright 2026 The Venetium-symbian Authors. GPL-3.0 (see LICENSE).
# Files from the web and to it, and the cache's disk, under qemu-arm
# (engine/venetium_symbian/shell/vs_downloads.h, vs_file_picker.cc, vs_disks.h):
# files.sh [CASE...], all side by side. Pictures and logs in ~/vs/files/CASE.
# Run inside tools/vs, after the engine's build.
source "$(dirname "$0")/../tools/env.sh"
P=18101; A=http://127.0.0.1:$P; O=~/vs/files; E="${ENGINE:-$VS_OUT/venetium_engine}"
mkdir -p "$O"
python3 "$VS_ROOT/tests/files-server.py" $P "$VS_ROOT/tests/pages/pic0.jpg" "$O/data" > "$O/server.log" 2>&1 & server=$!
trap 'kill $server 2>/dev/null' EXIT
OPEN="idle 1000
load $A/page
loaded 30000
idle 900"

# A file: asked for, there, opened, and in the list; and once more, by another name.
script_file() { cat <<END
$OPEN
tap 40 72
idle 900
shot 1-asked
ui answer:2
wait 2500
idle 600
shot 2-there
ui answer:2
wait 700
tap 40 72
idle 900
ui answer:2
wait 2500
ui answer:0
idle 500
ui downloads
idle 800
shot 3-list
ui row:file.sis
idle 700
ui answer:1
wait 900
idle 500
shot 4-one-deleted
END
}
look_file() { has "open: $D/e/Downloads/file.sis" && [ ! -e "$D/e/Downloads/file.sis" ] && cmp "$D/e/Downloads/file (1).sis" "$O/data" && [ "$(ls "$D/e/Downloads" | wc -l)" = 1 ] && grep -q "^done" "$D/home/profile/downloads"; }

script_cut() { cat <<END
$OPEN
tap 40 112
idle 900
ui answer:2
wait 12000
idle 600
shot 1-there
END
}
look_cut() { cmp "$D/e/Downloads/broken.zip" "$O/data" && grep -q "bytes=.*/cut/broken.zip" "$O/server.log"; }

# On another disk, how far it is, and stopped.
script_slow() { cat <<END
$OPEN
tap 40 152
idle 900
ui answer:1
idle 700
shot 1-which-disk
ui answer:1
idle 700
shot 2-to-c
ui answer:2
wait 2500
ui menu
idle 700
shot 3-menu
back
idle 400
ui downloads
idle 700
shot 4-running
ui row:slow.mp3
idle 600
shot 5-stop
ui answer:1
wait 1500
idle 600
shot 6-stopped
END
}
look_slow() { has "download: to .*/c/Downloads/slow.mp3" && has "stopped" && [ -z "$(ls "$D/c/Downloads")" ] && grep -q "^stopped" "$D/home/profile/downloads"; }

# In a tab of its own, which goes; no room; refused; a name no disk takes.
script_tab() { cat <<END
$OPEN
tap 40 192
idle 1500
shot 1-tab
ui answer:0
wait 1500
idle 500
shot 2-refused
tap 40 232
idle 900
ui answer:2
idle 700
shot 3-no-room
ui answer:0
wait 700
tap 40 272
idle 900
ui answer:2
wait 2000
idle 500
shot 4-odd-name
END
}
look_tab() { has "opened for a file: it goes" && [ "$(ls "$D/e/Downloads")" = "Мой_ файл_.txt" ] && [ "$(cat "$D/e/Downloads/"*)" = hello ]; }

script_picture() { cat <<END
$OPEN
hold 60 380
idle 900
shot 1-menu
ui command:Сохранить картинку
idle 900
ui answer:2
wait 2000
idle 500
shot 2-there
END
}
look_picture() { cmp "$D/e/Downloads/picture.jpg" "$VS_ROOT/tests/pages/pic0.jpg"; }

script_upload() { cat <<END
$OPEN
tap 60 318
idle 900
shot 1-disks
ui cancelsheet
idle 700
tap 60 318
idle 900
ui row:E:
idle 900
shot 2-folder
ui row:Images
idle 900
shot 3-pictures
ui row:pic.jpg
wait 1500
tap 60 468
idle 900
ui row:E:
idle 700
ui row:notes.txt
idle 400
ui row:song.mp3
idle 500
shot 4-two
ui sheetdone
wait 1500
idle 500
shot 5-page
END
}
look_upload() { has "PAGE nothing chosen" && has "PAGE chosen: pic.jpg $(stat -c %s "$D/e/Images/pic.jpg")" && has "PAGE uploaded: .* pic.jpg" && has "PAGE chosen: notes.txt 6, song.mp3 4" && has "PAGE uploaded: .*notes.txt, song.mp3"; }

# The cache: to E:, and the one on C: goes; then E: is away.
script_cache() { cat <<END
$OPEN
ui settings
idle 600
ui row:Диск для кэша
wait 700
idle 500
shot 1-disk
ui row:E:
idle 400
ui exit
wait 3000
END
}
then_cache() { cat <<END
$OPEN
wait 6000
ui settings
idle 600
ui row:Диск для кэша
wait 900
idle 500
shot 2-on-e
ui exit
wait 3000
END
}
look_cache() { has "the caches are in $D/home" && grep -aq "the caches are in $D/e/Cache" "$D/log2" && grep -aq "an old cache goes" "$D/log2" && [ -d "$D/e/Cache/Cache" ] && [ ! -d "$D/home/.config/content_shell/Cache" ] && [ -d "$D/home/.config/content_shell/Network" ]; }

has() { grep -aqE -- "$1" "$D/log"; }
run() {  # SCRIPT-FUNCTION LOG
  { printf 'drive C 144 %s/c\ndrive E 11700 %s/e\n' "$D" "$D"; "$1"; echo quit; } | sed -e "s|^shot \(.*\)|shot $D/\1.ppm|" > "$D/script"
  VENETIUM_HOME="$D/home" VSRUN_KERNEL=own VSRUN_SCRIPT="$D/script" timeout 110 qemu-arm -cpu arm1176 "$VS_WORK/vsrun" "$E" --vs-update-url=http://127.0.0.1:1/none > "$D/$2" 2>&1
  echo $? > "$D/$2.end"
}
one() {
  D="$O/$1"; rm -rf "$D"; mkdir -p "$D/home/profile" "$D/c" "$D/e/Images" "$D/e/Music"
  cp "$VS_ROOT/tests/pages/pic1.jpg" "$D/e/Images/pic.jpg"; echo hello > "$D/e/notes.txt"; echo abc > "$D/e/song.mp3"
  echo "language=${VS_LANGUAGE:-ru}" > "$D/home/profile/settings"
  run script_$1 log
  declare -F then_$1 > /dev/null && run then_$1 log2
  if look_$1 && ! grep -aqE "FAULT|FATAL|Check failed" "$D"/log*; then echo "$1: right"; else echo "$1: WRONG (ended with $(cat "$D/log.end")), $D/log"; fi
  for p in "$D"/*.ppm; do [ -e "$p" ] && pnmtopng "$p" > "${p%.ppm}.png" 2>/dev/null && rm "$p"; done
}
sleep 0.5
for c in ${@:-file cut slow tab picture upload cache}; do one $c & pids="$pids $!"; done
wait $pids
