# Runs ON the phone:  adb shell -T 'sh -s [readings]' < sampler.sh > sample.txt
#
# One reading about every 2.25 s (750 by default, 28 minutes): uptime,
# backlight, CPU times, core frequencies, GPU busy time, memory and swap
# counters, eMMC counters, free memory, and the names of the processes in the
# foreground. It only reads; nothing is written on the phone.
N=${1:-750}
echo "# start $(date '+%m-%d %H:%M:%S') profile=$(getprop persist.sys.lumia.perf_profile) $(wm size | tr '\n' ' ') $(wm density | tr '\n' ' ')"
echo "# cols: uptime bl | cpu(user nice sys idle iowait irq sirq) | f0 f1 f2 f3 | gpubusy(on total) gpuclk | vm: allocstall pgmajfault pgpgin pgsteal_direct_high pgsteal_direct_normal pswpin pswpout | mmc: rd_ios rd_sectors wr_ios wr_sectors io_ms | free cached | top"
n=0
while [ $n -lt $N ]; do
  read up rest < /proc/uptime
  read bl < /sys/class/leds/lcd-backlight/brightness
  read cpu < /proc/stat
  read f0 < /sys/devices/system/cpu/cpu0/cpufreq/scaling_cur_freq; read f1 < /sys/devices/system/cpu/cpu1/cpufreq/scaling_cur_freq
  read f2 < /sys/devices/system/cpu/cpu2/cpufreq/scaling_cur_freq; read f3 < /sys/devices/system/cpu/cpu3/cpufreq/scaling_cur_freq
  read gb < /sys/class/kgsl/kgsl-3d0/gpubusy; read gc < /sys/class/kgsl/kgsl-3d0/gpuclk
  vm=$(grep -E "^(allocstall|pgmajfault|pgpgin|pgsteal_direct_high|pgsteal_direct_normal|pswpin|pswpout) " /proc/vmstat | tr '\n' ' ')
  dk=$(grep " mmcblk0 " /proc/diskstats)
  set -- $dk
  mm=$(grep -E "^(MemFree|Cached):" /proc/meminfo | tr -s ' ' | cut -d' ' -f2 | tr '\n' ' ')
  ta=""; for p in $(cat /dev/cpuset/top-app/cgroup.procs 2>/dev/null); do c=""; read -r c < /proc/$p/cmdline 2>/dev/null; case "$c" in system_server|"") ;; *) ta="$ta,$c";; esac; done

  echo "$up $bl | ${cpu#cpu } | $f0 $f1 $f2 $f3 | $gb $gc | $vm| $4 $6 $8 ${10} ${13} | $mm| $ta"
  n=$((n + 1))
  sleep 2
done
echo "# end $(date '+%m-%d %H:%M:%S') profile=$(getprop persist.sys.lumia.perf_profile) $(wm size | tr '\n' ' ')"
