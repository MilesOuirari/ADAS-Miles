#!/bin/bash
# Replays all drives of a folder and compares them with the radar.
# usage: run_drives.sh <drive_test> <drives folder> <results folder> <detector.tflite> [signs.tflite] [extra drive_test options]
# JOBS=2 drives at a time, SECONDS_EACH= limits the length, PATTERN='*' chooses drives.
set -u
tool=$1; drives=$2; out=$3; det=$4; signs=${5:-}; shift; shift; shift; shift; [ $# -gt 0 ] && shift
mkdir -p "$out"; here=$(cd "$(dirname "$0")" && pwd)
one() {
    n=$(basename "$1")
    ffmpeg -nostdin -v error -threads 1 -f hevc -i "$1/video.hevc" ${SECONDS_EACH:+-frames:v $((SECONDS_EACH * 20))} -f rawvideo -pix_fmt yuv420p - 2>/dev/null |
        "$tool" --drive "$1" --detector "$det" ${signs:+--signs "$signs"} --out "$out/$n.csv" "${@:2}" | sed "s/^/$n: /"
}
export -f one; export tool out det signs
ls -d "$drives"/${PATTERN:-*}/ | sed 's#/$##' | xargs -P "${JOBS:-2}" -I{} bash -c 'one "$@"' _ {} "$@"
"${PYTHON:-python3}" "$here/evaluate.py" "$drives" "$out"
