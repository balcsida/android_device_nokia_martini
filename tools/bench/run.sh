#!/bin/bash
# Measures how the phone on adb runs. See README.md next to this file.
#
# usage: run.sh watch <dir> [seconds]             sample while you use the phone (300 s)
#        run.sh bench <dir> [rounds] [package ...]  scripted app starts and scrolling (3 rounds)
here=$(cd "$(dirname "$0")" && pwd)
usage() { sed -n '4,5p' "$0" | sed 's/^# //'; exit 2; }
mode=$1; out=$2
[ -n "$out" ] || usage
shift 2
case "$mode" in watch|bench) ;; *) usage;; esac
adb get-state > /dev/null 2>&1 || { echo "No phone on adb."; exit 1; }
mkdir -p "$out" || exit 1

sampler=""; stayon=""
cleanup() {
  if [ -n "$sampler" ]; then kill "$sampler" 2> /dev/null; wait "$sampler" 2> /dev/null; fi
  [ -n "$stayon" ] && adb shell settings put global stay_on_while_plugged_in "$stayon" > /dev/null 2>&1
}
trap cleanup EXIT
trap 'exit 130' INT TERM

if [ "$mode" = "watch" ]; then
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
  locked=$(adb shell 'dumpsys trust 2>/dev/null | grep -o -m1 "deviceLocked=[01]"' | tr -d '\r')
  if [ "$locked" != "deviceLocked=0" ]; then
    echo "Unlock the phone first. This script never enters a PIN."
    exit 1
  fi
  # Keep the screen on for the run, and put the setting back at the end.
  stayon=$(adb shell settings get global stay_on_while_plugged_in | tr -d '\r')
  case "$stayon" in ""|*[!0-9]*) stayon=0;; esac
  adb shell svc power stayon usb
  adb shell -T 'sh -s' < "$here/sampler.sh" > "$out/sample.txt" 2>&1 &
  sampler=$!
  adb shell dumpsys graphicsstats > "$out/gfx-before.txt" 2>&1
  adb shell -T "sh -s $rounds $*" < "$here/bench.sh" | tee "$out/bench.txt"
  adb shell dumpsys graphicsstats > "$out/gfx-after.txt" 2>&1
fi
cleanup; sampler=""; stayon=""
echo
bash "$here/analyse.sh" "$out"
