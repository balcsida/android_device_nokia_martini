# Runs ON the phone:  adb shell -T 'sh -s <rounds> <dir on the phone> [hold seconds] [home]' < shade.sh
#
# Pulls the notification shade down and pushes it up again <rounds> times
# from the home screen. It sends swipes and the home key only: no taps and no
# text. It does not unlock the phone, and it does nothing when the phone is
# locked. With home 1 it goes home before every pull, so each pull is a first
# pull, which is where the shade has its longest frames.
#
# Per round it prints the CPU time (ticks of 10 ms), page faults and context
# switches of SystemUI's main thread and RenderThread, the major faults of the
# whole system and the wall time, and it writes the round's frame timings
# (dumpsys gfxinfo framestats) to <dir>/fs-<round>.txt. The CPU clocks are
# sampled every 50 ms into <dir>/freq.txt.
R=${1:-5}; OUT=${2:-/data/local/tmp/martini-shade}; HOLD=${3:-1.5}; GOHOME=${4:-0}
case "$R$GOHOME" in *[!0-9]*) echo "rounds and home must be numbers"; exit 2;; esac
locked=$(dumpsys trust 2>/dev/null | grep -o -m1 "deviceLocked=[01]")
[ "$locked" = "deviceLocked=0" ] || { echo "The phone is locked: not running."; exit 1; }
mkdir -p "$OUT" && rm -f "$OUT"/fs-*.txt "$OUT"/freq.txt "$OUT"/stop
size=$(wm size | tail -1); size=${size##* }; W=${size%x*}; H=${size#*x}
X=$((W / 2)); SHADE=$((H * 70 / 100)); TOP=$((H * 8 / 100))
P=$(pidof com.android.systemui)
RT=""
for t in /proc/$P/task/*; do read -r c < $t/comm; [ "$c" = "RenderThread" ] && RT=${t##*/}; done
[ -n "$P" ] && [ -n "$RT" ] || { echo "SystemUI or its RenderThread not found"; exit 1; }

th() { # <tid>: "utime+stime majflt minflt voluntary nonvoluntary" of a SystemUI thread
  read -r s < /proc/$P/task/$1/stat; v=$(grep -E "^(voluntary|nonvoluntary)_ctxt_switches" /proc/$P/task/$1/status | tr -s " \t" " " | cut -d" " -f2 | tr "\n" " ")
  s=${s#*) }; set -- $s
  # after "pid (comm) ": minflt is $8, majflt ${10}, utime ${12}, stime ${13}
  echo "$(( ${12} + ${13} )) ${10} $8 $v"
}
sysmaj() { grep -m1 '^pgmajfault ' /proc/vmstat | cut -d' ' -f2; }
cs() { read -r u < /proc/uptime; u=${u%% *}; echo ${u%.*}${u#*.}; }   # uptime in 1/100 s

echo "# start $(date '+%H:%M:%S') up $(cut -d' ' -f1 /proc/uptime) size ${W}x${H} profile $(getprop persist.sys.lumia.perf_profile) home $GOHOME"
echo "# CPU floors: $(cat /sys/devices/system/cpu/cpu*/cpufreq/scaling_min_freq | tr "\n" " ")"
echo "# round  main: cpu majflt minflt vcsw ivcsw  render: cpu majflt minflt vcsw ivcsw  system majflt  ms"
( while [ ! -f "$OUT/stop" ]; do
    read -r u < /proc/uptime; f=""
    for c in 0 1 2 3; do read -r x < /sys/devices/system/cpu/cpu$c/cpufreq/scaling_cur_freq; f="$f $x"; done
    echo "${u%% *}$f"; sleep 0.05
  done ) > "$OUT/freq.txt" &
FP=$!
input keyevent 3; sleep 2
dumpsys gfxinfo com.android.systemui reset > /dev/null
r=1
while [ $r -le $R ]; do
  if [ "$GOHOME" = 1 ] && [ $r -gt 1 ]; then input keyevent 3; sleep 2; fi
  echo "# round $r at up $(cut -d" " -f1 /proc/uptime)"
  m0=$(th $P); t0=$(th $RT); s0=$(sysmaj); w0=$(cs)
  input swipe $X 10 $X $SHADE 250; sleep $HOLD
  input swipe $X $SHADE $X $TOP 250; sleep $HOLD
  m1=$(th $P); t1=$(th $RT); s1=$(sysmaj); w1=$(cs)
  set -- $m0 $m1; md="$(( $6 - $1 )) $(( $7 - $2 )) $(( $8 - $3 )) $(( $9 - $4 )) $(( ${10} - $5 ))"
  set -- $t0 $t1; td="$(( $6 - $1 )) $(( $7 - $2 )) $(( $8 - $3 )) $(( $9 - $4 )) $(( ${10} - $5 ))"
  echo "$r  $md  $td  $(( s1 - s0 ))  $(( (w1 - w0) * 10 ))"
  dumpsys gfxinfo com.android.systemui framestats > "$OUT/fs-$r.txt"
  dumpsys gfxinfo com.android.systemui reset > /dev/null
  r=$((r + 1))
done
# Let the clock sampler end by itself: a killed job makes the shell print
# "Terminated" and can cut a command substitution short.
touch "$OUT/stop"; wait $FP; rm -f "$OUT/stop"
awk '{ n++; for (i = 2; i <= 5; i++) { s[i] += $i; if ($i >= 1728000) h[i]++ } }
  END { if (!n) exit; printf "# CPU clocks over %d samples:", n
        for (i = 2; i <= 5; i++) printf " cpu%d %.0f MHz, %.0f%% at 1.7 GHz or more;", i - 2, s[i] / n / 1000, 100 * h[i] / n
        print "" }' "$OUT/freq.txt"
echo "# end $(date '+%H:%M:%S') up $(cut -d' ' -f1 /proc/uptime)"
