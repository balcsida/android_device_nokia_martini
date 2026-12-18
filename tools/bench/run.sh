#!/bin/bash
# Measures how the phone on adb runs. See README.md next to this file.
#
# usage: run.sh watch <dir> [seconds]             sample while you use the phone (300 s)
#        run.sh bench <dir> [rounds] [package ...]  scripted app starts and scrolling (3 rounds)
#        run.sh shade <dir> [rounds] [home] [us]    notification shade pulls (5 rounds, home 1)
here=$(cd "$(dirname "$0")" && pwd)
usage() { sed -n '4,6p' "$0" | sed 's/^# //'; exit 2; }
# Git Bash would turn the phone's paths (/data/...) into Windows paths.
export MSYS_NO_PATHCONV=1 MSYS2_ARG_CONV_EXCL='*'
mode=$1; out=$2
[ -n "$out" ] || usage
shift 2
case "$mode" in watch|bench|shade) ;; *) usage;; esac
adb get-state > /dev/null 2>&1 || { echo "No phone on adb."; exit 1; }
mkdir -p "$out" || exit 1

sampler=""; stayon=""; bmode=""; bright=""
cleanup() {
  if [ -n "$sampler" ]; then kill "$sampler" 2> /dev/null; wait "$sampler" 2> /dev/null; fi
  [ -n "$stayon" ] && adb shell settings put global stay_on_while_plugged_in "$stayon" > /dev/null 2>&1
  [ -n "$bmode" ] && adb shell "cmd display set-brightness $bright; settings put system screen_brightness_mode $bmode" > /dev/null 2>&1
}
trap cleanup EXIT
trap 'exit 130' INT TERM

unlocked() {
  locked=$(adb shell 'dumpsys trust 2>/dev/null | grep -o -m1 "deviceLocked=[01]"' | tr -d '\r')
  [ "$locked" = "deviceLocked=0" ] && return 0
  echo "Unlock the phone first. This script never enters a PIN."
  return 1
}
# Keep the screen on for the run, and put the setting back at the end.
keep_screen_on() {
  stayon=$(adb shell settings get global stay_on_while_plugged_in | tr -d '\r')
  case "$stayon" in ""|*[!0-9]*) stayon=0;; esac
  adb shell svc power stayon usb
  # The lowest brightness while the test runs; cleanup puts the user's setting back.
  bmode=$(adb shell settings get system screen_brightness_mode | tr -d '\r')
  bright=$(adb shell cmd display get-brightness | tr -d '\r')
  case "$bmode/$bright" in [01]/[0-9]*) ;; *) bmode=""; return;; esac
  case "$bright" in *[!0-9.]*) bmode=""; return;; esac
  adb shell "settings put system screen_brightness_mode 0; cmd display set-brightness 0"
}

if [ "$mode" = "shade" ]; then
  rounds=${1:-5}; home=${2:-1}; us=${3:-0}
  case "$rounds$home$us" in ""|*[!0-9]*) usage;; esac
  unlocked || exit 1
  keep_screen_on
  dir=/data/local/tmp/martini-shade
  if [ "$us" != 0 ]; then
    adb shell "rm -f $dir.trace; am profile start --sampling $us com.android.systemui $dir.trace"
  fi
  echo "Pulling the shade $rounds times."
  adb shell -T "sh -s $rounds $dir 1.5 $home" < "$here/shade.sh" | tr -d '\r' > "$out/shade.txt"
  if [ "$us" != 0 ]; then
    adb shell am profile stop com.android.systemui
    sleep 3   # the trace is written after the stop returns
    adb exec-out cat "$dir.trace" > "$out/sysui.trace"
    adb shell rm -f "$dir.trace"
  fi
  rm -f "$out"/fs-*.txt
  for f in $(adb shell ls "$dir" | tr -d '\r'); do
    case "$f" in fs-*.txt|freq.txt) adb exec-out cat "$dir/$f" > "$out/$f";; esac
  done
  adb shell rm -rf "$dir"
elif [ "$mode" = "watch" ]; then
  seconds=${1:-300}
  case "$seconds" in ""|*[!0-9]*) usage;; esac
  adb shell dumpsys graphicsstats > "$out/gfx-before.txt" 2>&1
  echo "Sampling for $seconds seconds. Use the phone now."
  # One reading takes about 2.25 s.
  adb shell -T "sh -s $((seconds * 4 / 9 + 1))" < "$here/sampler.sh" > "$out/sample.txt" 2>&1
  adb shell dumpsys graphicsstats > "$out/gfx-after.txt" 2>&1
else
  rounds=${1:-3}
  [ $# -gt 0 ] && shift
  case "$rounds" in ""|*[!0-9]*) usage;; esac
  for p in "$@"; do
    case "$p" in ""|*[!A-Za-z0-9_.]*) echo "Not a package name: $p"; exit 2;; esac
  done
  unlocked || exit 1
  keep_screen_on
  adb shell -T 'sh -s' < "$here/sampler.sh" > "$out/sample.txt" 2>&1 &
  sampler=$!
  adb shell dumpsys graphicsstats > "$out/gfx-before.txt" 2>&1
  adb shell -T "sh -s $rounds $*" < "$here/bench.sh" | tee "$out/bench.txt"
  adb shell dumpsys graphicsstats > "$out/gfx-after.txt" 2>&1
fi
cleanup; sampler=""; stayon=""; bmode=""
echo
bash "$here/analyse.sh" "$out"
