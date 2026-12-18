# Measuring how the phone runs

Scripts for a phone on adb and a PC with bash, awk and adb (Git Bash on
Windows is enough; `arttrace.py` needs Python 3). They are not part of the
build.

## While you use the phone

    tools/bench/run.sh watch out 300

Samples for 300 seconds and changes nothing on the phone. Use the phone
meanwhile. At the end it prints, for the time the screen was on and off:

- how busy the eMMC was and how much was read from it
- major page faults (code that had to be read from storage again)
- direct reclaim stalls (a thread had to free memory itself before it
  could go on, which is what a hang looks like in numbers)
- CPU and GPU load, CPU time spent waiting for storage, swap in and out
- the same for each set of foreground apps
- the frame statistics of every app that drew at least 30 frames

## Scripted

    tools/bench/run.sh bench out 3 [package ...]

Starts Settings, Clock, Calculator, Files, Phone and Messaging one after
the other, the Play Store when it is there, and the packages you add (a
browser, for example), in three rounds. For each app: `am start -W`, two
swipes down and one up, home, the notification shade down and up. A round
of ten apps takes about two minutes. The launch times of every round are
printed as well.

- Unlock the phone first. The script never enters a PIN and does nothing
  on a locked phone.
- It sends swipes and the home key only: no taps and no text.
- It keeps the screen on at the lowest brightness while it runs
  (`stay_on_while_plugged_in`, `cmd display set-brightness`) and sets both
  back at the end.
- An app that opens with a question (a permission, a first-run page) gets
  the swipes on that page and has no launch time. Answer those once by
  hand before a run.
- The first minutes after a restart and after the first unlock are busy on
  their own. Wait until the phone is quiet.

To see which of the apps the phone has, and where the swipes go for its
screen size:

    adb shell -T 'sh -s list' < tools/bench/bench.sh

## The notification shade

    tools/bench/run.sh shade out 5 1 [10000]

Pulls the notification shade down and pushes it up again five times from
the home screen, with Home before every pull (`1`; with `0` it pulls again
right away). A pull after Home is a first pull, which is where the shade
had its longest frames. The same rules as above: unlock first, swipes and
the home key only, the screen is kept on while it runs.

It prints for each round the CPU time, page faults and context switches of
SystemUI's main thread and RenderThread, the CPU floors and clocks, then
the frame phases of every SystemUI window and the three longest shade
frames of each round (`frames.awk`). A long `layout` is measure and layout
on the main thread. A long `start` means the main thread was busy with
something else when the frame was due.

The last number turns on ART's sampling profiler for SystemUI, one sample
every 10000 us. At 10 ms the frame times were the same as without the
profiler, at 5 ms they were a lot longer. The trace is saved as
`sysui.trace`, and `arttrace.py` sums it up:

    python3 tools/bench/arttrace.py busy out/sysui.trace --min 100
    python3 tools/bench/arttrace.py calls out/sysui.trace ViewRootImpl.performTraversals --min 80
    python3 tools/bench/arttrace.py grep out/sysui.trace KeyguardSecurityViewFlipper
    python3 tools/bench/arttrace.py owners out/sysui.trace
    python3 tools/bench/arttrace.py methods out/sysui.trace --from 8 --to 9

`busy` lists the stretches in which the main thread was not waiting for a
message, `calls` the long calls of one method and where their time went,
`grep` the heaviest stacks through a class, `owners` the busy time by
SystemUI package and `methods` the time per method.

## The files

`run.sh` writes `sample.txt`, `bench.txt` and two `dumpsys graphicsstats`
dumps into the directory. `analyse.sh <dir>` prints the numbers again.
The files name every app that was in the foreground or drew frames.
`run.sh shade` writes `shade.txt`, the frame timings of each round
(`fs-<round>.txt`), the CPU clocks every 50 ms (`freq.txt`) and with the
profiler `sysui.trace`.

## Numbers so far

RM-1045 at 720x1280, "High performance" profile, with Google apps.

| While the screen was on | 17 Dec 2026 build, by hand | 18 Dec 2026 build, scripted |
| --- | --- | --- |
| eMMC busy | 64% | 13% |
| read from the eMMC | 56 MB/s | 7.4 MB/s |
| major page faults | 282/s | 114/s |
| direct reclaim stalls | 98/s | 8/s |
| CPU time waiting for storage | 22% | 7% |
| read per major fault | 195 kB | 65 kB |
| janky frames, notification shade | 20% | 13% |
| janky frames, launcher | 5% | 3% |

The first column is four minutes of normal use 15 hours after boot, the
second one three rounds of ten apps 50 minutes after boot. Between the two
are the commits that set `PRODUCT_ENABLE_UFFD_GC`, `read_ahead_kb` and
`dalvik.vm.madvise.*`, and the Google app was uninstalled. The two are not
the same workload, so they show a direction and no exact gain.

Launch times on the 18 December build: the first start after a restart
took 0.8 to 1.7 s for the apps above and 6.5 s for a browser, later starts
0.14 to 0.6 s (the browser about 1.1 s).

The notification shade on the 18 December build, five pulls with Home
before each, cores at 2.15 GHz:

| | before the SystemUI patch | with it |
| --- | --- | --- |
| longest frame of a pull | 145-154 ms | 45-53 ms |
| of that, measure and layout | 125-131 ms | under 10 ms |
| shade frames past the deadline | 4% | 3% |

The patch is `frameworks/base/0002` in
[martini-manifests](https://github.com/balcsida/martini-manifests/tree/lineage-23.2/lineageos-23.2/patches/frameworks/base):
the hidden PIN pad was measured with the shade every time. The first pull
after a restart still takes about half a second, while SystemUI reads its
code from storage.
