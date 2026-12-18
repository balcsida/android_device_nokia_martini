# Runs ON the phone:  adb shell -T 'sh -s <rounds> [package ...]' < bench.sh
#                     adb shell -T 'sh -s list [package ...]' < bench.sh
#
# Starts each app with "am start -W", scrolls down twice and up once, goes
# home and pulls the notification shade down and up again. It sends swipes and
# the home key only: no taps and no text. It does not unlock the phone, and it
# does nothing when the phone is locked.
#
# "list" only shows which of the apps the phone has and where it would swipe.
MODE=${1:-3}
[ $# -gt 0 ] && shift
APPS="com.android.settings com.android.vending com.android.deskclock com.android.calculator2 com.android.documentsui com.android.dialer com.android.messaging $*"

launcher() {
  cmd package resolve-activity --brief -a android.intent.action.MAIN -c android.intent.category.LAUNCHER "$1" 2>/dev/null | tail -1
}

# The size apps see: the override when there is one ("wm size" prints it last).
size=$(wm size | tail -1); size=${size##* }
W=${size%x*}; H=${size#*x}
X=$((W / 2)); DOWN=$((H * 78 / 100)); UP=$((H * 23 / 100)); MID=$((H * 31 / 100)); SHADE=$((H * 70 / 100)); TOP=$((H * 8 / 100))

if [ "$MODE" = "list" ]; then
  echo "screen ${W}x${H}: scroll $X,$DOWN to $X,$UP and $X,$MID to $X,$DOWN, shade $X,10 to $X,$SHADE and back to $X,$TOP"
  for p in $APPS; do
    c=$(launcher $p)
    case "$c" in */*) echo "$p -> $c";; *) echo "$p -> not on this phone";; esac
  done
  exit 0
fi

R=$MODE
case "$R" in ""|*[!0-9]*) echo "usage: sh -s <rounds>|list [package ...]"; exit 2;; esac
locked=$(dumpsys trust 2>/dev/null | grep -o -m1 "deviceLocked=[01]")
[ "$locked" = "deviceLocked=0" ] || { echo "phone is locked ($locked): not running"; exit 1; }

echo "# start $(date '+%H:%M:%S') up $(cut -d' ' -f1 /proc/uptime) rounds $R size ${W}x${H} profile $(getprop persist.sys.lumia.perf_profile)"
input keyevent 3; sleep 2
r=1
while [ $r -le $R ]; do
  echo "# round $r up $(cut -d' ' -f1 /proc/uptime) free_kb $(grep -m1 MemFree /proc/meminfo | tr -s ' ' | cut -d' ' -f2) swapfree_kb $(grep -m1 SwapFree /proc/meminfo | tr -s ' ' | cut -d' ' -f2)"
  for p in $APPS; do
    c=$(launcher $p)
    case "$c" in */*) ;; *) continue;; esac
    o=$(am start -W -n "$c" 2>&1 | tr '\n' ' ')
    st=${o##*LaunchState: }; st=${st%% *}; tt=${o##*TotalTime: }; tt=${tt%% *}; wt=${o##*WaitTime: }; wt=${wt%% *}
    # No time when something else came up instead of the app (a permission question, a first-run page).
    case "$o" in *TotalTime:*) ;; *) st="?"; tt="?"; wt="?";; esac
    echo "round $r $p $st total_ms $tt wait_ms $wt"
    sleep 2
    input swipe $X $DOWN $X $UP 200; sleep 1
    input swipe $X $DOWN $X $UP 200; sleep 1
    input swipe $X $MID $X $DOWN 200; sleep 1
    input keyevent 3; sleep 2
    input swipe $X 10 $X $SHADE 250; sleep 2
    input swipe $X $SHADE $X $TOP 250; sleep 1
  done
  r=$((r + 1))
done
input keyevent 3
echo "# end $(date '+%H:%M:%S') up $(cut -d' ' -f1 /proc/uptime)"
