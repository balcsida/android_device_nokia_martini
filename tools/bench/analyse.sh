#!/bin/bash
# usage: analyse.sh <dir>     prints the numbers of a directory that run.sh wrote
D=$1
here=$(cd "$(dirname "$0")" && pwd)
if [ -f "$D/shade.txt" ]; then
  grep -v "^# round" "$D/shade.txt"
  echo
  awk -f "$here/frames.awk" "$D"/fs-*.txt
  if [ -s "$D/sysui.trace" ]; then
    echo
    echo "SystemUI profile in $D/sysui.trace, for example:"
    echo "  python3 $here/arttrace.py busy $D/sysui.trace --min 100"
  fi
  exit 0
fi
[ -f "$D/sample.txt" ] || { echo "usage: analyse.sh <directory written by run.sh>"; exit 1; }

# The sampler's readings between two uptimes, through sample.awk.
win() {
  awk -v a="$1" -v b="$2" '/^#/ { next } $1 + 0 >= a && $1 + 0 <= b' "$D/sample.txt" | awk -f "$here/sample.awk"
}

if [ -s "$D/bench.txt" ] && grep -q "^# end" "$D/bench.txt"; then
  b0=$(awk '/^# start/ { for (i = 1; i <= NF; i++) if ($i == "up") print $(i + 1) }' "$D/bench.txt")
  b1=$(awk '/^# end/ { for (i = 1; i <= NF; i++) if ($i == "up") print $(i + 1) }' "$D/bench.txt")
  echo "=== the whole benchmark"
  win "$b0" "$b1"
  awk -v end="$b1" '/^# round/ { if (n) print n, s, $5; n = $3; s = $5 } END { if (n) print n, s, end }' "$D/bench.txt" |
  while read -r n s e; do
    echo "=== round $n"
    win "$s" "$e" | sed -n '2,4p'
  done
  echo "=== launch times in ms, by round"
  grep "^round" "$D/bench.txt" | awk '
    { if (!($3 in t)) order[++k] = $3; t[$3] = t[$3] sprintf("  %-4s %5s", $4, $6) }
    END { for (i = 1; i <= k; i++) printf "%-28s%s\n", order[i], t[order[i]] }'
  grep "^round" "$D/bench.txt" | awk '
    { n[$2]++; if ($4 == "COLD") c[$2]++; if ($6 + 0 > 0) { s[$2] += $6; m[$2]++ } }
    END { for (r in n) printf "round %s: %d of %d starts cold, mean %d ms over %d timed\n", r, c[r], n[r], (m[r] ? s[r] / m[r] : 0), m[r] }' | sort
else
  echo "=== the whole sample"
  awk -f "$here/sample.awk" "$D/sample.txt"
fi

if [ -s "$D/gfx-before.txt" ] && [ -s "$D/gfx-after.txt" ]; then
  echo "=== frames (apps with at least 30)"
  awk -f "$here/gfxdiff.awk" "$D/gfx-before.txt" "$D/gfx-after.txt" | sort -rn
fi
