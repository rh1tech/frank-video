#!/bin/bash
# frank-video — any film into what the player shows at its best: MPEG-1 video
# as large as fits the board's SRAM (640x360 for 16:9, 640x272 for cinema,
# 560x416 for 4:3), at the film's own rate up to 30 pictures a second, with
# stereo MPEG layer 2 sound.
#
#   tools/convert_video.sh film.mkv [film.mpg]
#   SMALL=1 tools/convert_video.sh ...    320 pixels wide, a third of the size
#   START=60 LENGTH=30 tools/convert_video.sh ...   a part of it, in seconds
#
# Needs ffmpeg and ffprobe.
#
# Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
# SPDX-License-Identifier: GPL-3.0-or-later
set -euo pipefail

[ $# -ge 1 ] || { echo "usage: $0 film [film.mpg]" >&2; exit 1; }
in=$1
[ -f "$in" ] || { echo "$0: no $in" >&2; exit 1; }
out=${2:-${in%.*}.mpg}
[ "$in" -ef "$out" ] && { echo "$0: $in would be written over: name the new file" >&2; exit 1; }

# the picture as a player shows it: turned, and with its pixels' shape
probe() { ffprobe -v error -select_streams v:0 -show_entries "$1" -of default=nw=1:nk=1 "$in" | head -1; }
w=$(probe stream=width) h=$(probe stream=height)
[ -n "$w" ] || { echo "$0: no video in $in" >&2; exit 1; }
sar=$(probe stream=sample_aspect_ratio) turn=$(probe stream_side_data=rotation) fps=$(probe stream=avg_frame_rate)

read -r W H R <<<"$(awk -v w="$w" -v h="$h" -v sar="$sar" -v turn="${turn:-0}" -v fps="$fps" -v small="${SMALL:-0}" 'BEGIN {
    split(sar, s, ":"); if (s[1] > 0 && s[2] > 0) w = w * s[1] / s[2]
    turn = turn < 0 ? -turn : turn; if (turn == 90 || turn == 270) { t = w; w = h; h = t }
    a = w / h; most = small ? 300 : 920             # macroblocks: what the SRAM takes
    for (W = small ? 320 : 640; W > 64; W -= 16) {
        H = int(W / a / 2 + 0.5) * 2
        if (H <= (small ? 240 : 480) && (W / 16) * int((H + 15) / 16) <= most) break
    }
    n = split(fps, f, "/"); r = n > 1 && f[2] > 0 ? f[1] / f[2] : fps
    while (r > 30.5) r /= 2                         # 50 and 60: every other picture
    split("24000/1001 24 25 30000/1001 30", rate, " "); split("23.976 24 25 29.97 30", v, " ")
    for (i = 1; i <= 5; i++) { d = r - v[i]; d = d < 0 ? -d : d; if (i == 1 || d < least) { least = d; R = rate[i] } }
    print W, H, R }')"
echo "$in: ${W}x${H}, $R pictures a second -> $out"

ffmpeg -hide_banner -loglevel warning -stats -y ${START:+-ss "$START"} -i "$in" ${LENGTH:+-t "$LENGTH"} \
    -map 0:v:0 -map '0:a:0?' -sn -dn \
    -vf "scale=$W:$H:flags=lanczos,setsar=1" -r "$R" -pix_fmt yuv420p \
    -c:v mpeg1video -q:v 3 -maxrate 4000k -bufsize 1800k -g 15 -bf 2 -b_strategy 1 -mbd rd -trellis 2 -cmp 2 -subcmp 2 \
    -c:a mp2 -b:a 224k -ar 48000 -ac 2 \
    -f mpeg -muxrate 6000k "$out"
ls -lh "$out"
