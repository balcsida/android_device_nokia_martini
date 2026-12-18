# usage: awk -f gfxdiff.awk before.txt after.txt  -> per package: frames, janky, percentiles of the difference
FNR == 1 { sign = (NR == FNR) ? -1 : 1 }
/^Package:/ { pkg = $2; sub(/,$/, "", pkg) }
/^Total frames rendered:/ { fr[pkg] += sign * $4 }
/^Janky frames:/ { jk[pkg] += sign * $3 }
/^Number Slow UI thread:/ { ui[pkg] += sign * $5 }
/^Number Missed Vsync:/ { vs[pkg] += sign * $4 }
/^Number Slow issue draw commands:/ { dr[pkg] += sign * $6 }
/^HISTOGRAM:/ { for (i = 2; i <= NF; i++) { split($i, kv, "="); b = kv[1]; sub(/ms$/, "", b); h[pkg, b + 0] += sign * kv[2]; bins[b + 0] = 1 } }
END {
  nb = 0; for (b in bins) order[++nb] = b + 0
  for (i = 1; i <= nb; i++) for (j = i + 1; j <= nb; j++) if (order[j] < order[i]) { t = order[i]; order[i] = order[j]; order[j] = t }
  for (p in fr) if (fr[p] >= 30) {
    tot = 0; for (i = 1; i <= nb; i++) tot += h[p, order[i]]
    split("0.5 0.9 0.95 0.99", q, " "); out = ""
    for (k = 1; k <= 4; k++) { acc = 0; val = "-"; for (i = 1; i <= nb; i++) { acc += h[p, order[i]]; if (tot > 0 && acc >= q[k] * tot) { val = order[i]; break } } out = out sprintf(" p%s %sms", q[k] * 100, val) }
    printf "%6d frames  janky %5.1f%%  slow UI %5.1f%%  slow draw %5.1f%%  missed vsync %5.1f%% |%s  %s\n", fr[p], 100 * jk[p] / fr[p], 100 * ui[p] / fr[p], 100 * dr[p] / fr[p], 100 * vs[p] / fr[p], out, p
  }
}
