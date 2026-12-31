#!/bin/bash
# Copyright 2026 The Venetium-symbian Authors. GPL-3.0 (see LICENSE).
# Films of several kinds with their parameters changed (vs_h264_order.h): what is said of
# them is right, and FFmpeg reads the same out of both but for what is said of the order
# (its pictures cannot be compared: it believes that, and drops those that come late).
source "$(dirname "$0")/../tools/env.sh"
O=~/vs/h264; rm -rf "$O"; mkdir -p "$O"; cd "$O"
"$VS_CLANG/clang++" -std=c++20 -g -O1 -fsanitize=address,undefined -Wall "$VS_ROOT/tests/h264-order-test.cc" -o test 2> build.log ||
  g++ -std=c++20 -g -O1 -fsanitize=address,undefined -Wall "$VS_ROOT/tests/h264-order-test.cc" -o test || exit 1
F="$VS_ROOT/tests/pages/film.mp4"
read_() { ffmpeg -hide_banner -i $1 -c copy -bsf:v trace_headers -f null - 2>&1 | grep trace_headers | sed -E "s/^\[[^]]*\] *[0-9]* *//" | awk '{print $1, $NF}'; }
one() {  # NAME ORDER FFMPEG-ARGUMENTS...
  n=$1; order=$2; shift 2
  ffmpeg -v error -y -i "$F" -an -t 2 -c:v libx264 -pix_fmt yuv420p "$@" -f h264 $n.h264 || return
  said=$(./test $n.h264 $n-changed.h264 2> $n.err)
  now=$(./test $n-changed.h264 $n-again.h264 2>> $n.err)
  read_ $n.h264 > $n.was; read_ $n-changed.h264 > $n.is
  other=$(diff $n.was $n.is | grep '^[<>]' | grep -vE "^. (vui_parameters_present_flag|bitstream_restriction_flag|motion_vectors_over|max_(bytes|bits)_per|log2_max_mv|max_num_reorder|max_dec_frame|rbsp_|[a-z_]*_present_flag 0|low_delay|fixed_frame)" | head -3)
  if [ "$said" = $order ] && [ "$now" = 0 ] && [ -s $n.is ] && [ -z "$other" ] && [ ! -s $n.err ]; then echo "$n: right"; else echo "$n: WRONG (said $said, then $now; $other) $(head -c 300 $n.err)"; fi
}
one baseline 0 -profile:v baseline &
one main 1 -profile:v main -bf 2 -b-pyramid none &
one pyramid 2 -profile:v high -bf 3 &
one alone 0 -profile:v high -bf 0 -refs 1 &
one rates 1 -profile:v main -bf 1 -b:v 500k -minrate 500k -maxrate 500k -bufsize 500k -x264-params nal-hrd=cbr:pic-struct=1 &
one matrix 2 -profile:v high -bf 3 -x264-params cqm=jvt:8x8dct=1 &
one colors 2 -profile:v high -bf 3 -color_primaries bt709 -color_trc bt709 -colorspace bt709 -aspect 4:3 &
wait
g++ -std=c++20 -g -O1 -fsanitize=address,undefined -Wall "$VS_ROOT/tests/film-copy-test.cc" -o copy-test && ./copy-test 2>&1 | head -20
