# Frame phases from "dumpsys gfxinfo <package> framestats" dumps (the fs-*.txt that shade.sh writes).
# usage: awk -f frames.awk fs-1.txt fs-2.txt ...
#
# For every window: frames, frames past their deadline, and the mean and maximum
# of each phase in ms. Then for each file (one round) the three longest frames of
# the notification shade. A long "layout" is measure and layout on the main thread;
# a long "start" means the main thread was busy with something else when the frame
# was due.
BEGIN {
  np = split("start input anim layout record syncwait sync issue swap", P, " ")
  split("IntendedVsync HandleInputStart AnimationStart PerformTraversalsStart DrawStart SyncQueued SyncStart IssueDrawCommandsStart SwapBuffers", A, " ")
  split("HandleInputStart AnimationStart PerformTraversalsStart DrawStart SyncQueued SyncStart IssueDrawCommandsStart SwapBuffers FrameCompleted", Z, " ")
  P[++np] = "total"; A[np] = "IntendedVsync"; Z[np] = "FrameCompleted"
}
FNR == 1 { file = FILENAME; sub(/.*\//, "", file); files[++nf] = file }
{ sub(/\r$/, "") }
/^ *Window:/ { w = $0; sub(/^ *Window: */, "", w); sub(/.*\//, "", w); next }
/---PROFILEDATA---/ { inside = !inside; hdr = 0; next }
!inside { next }
{
  n = split($0, c, ",")
  if (!hdr) { for (i = 1; i <= n; i++) col[c[i]] = i; hdr = 1; next }
  if (c[col["Flags"]] != 0 || c[col["FrameCompleted"]] <= 0) next
  if (!(w in frames)) wins[++nw] = w
  frames[w]++
  late = (c[col["FrameCompleted"]] > c[col["FrameDeadline"]])
  if (late) lates[w]++
  for (i = 1; i <= np; i++) {
    v = (c[col[Z[i]]] - c[col[A[i]]]) / 1e6
    sum[w, i] += v; if (v > max[w, i]) max[w, i] = v
    if (late) lsum[w, i] += v
  }
  if (w ~ /NotificationShade$/) {
    t = (c[col["FrameCompleted"]] - c[col["IntendedVsync"]]) / 1e6
    d = sprintf("%.0f (layout %.0f, start %.0f)", t, (c[col["DrawStart"]] - c[col["PerformTraversalsStart"]]) / 1e6, (c[col["HandleInputStart"]] - c[col["IntendedVsync"]]) / 1e6)
    sf[file]++; if (late) sl[file]++
    # keep the three longest of this file
    for (k = 1; k <= 3; k++) if (!((file, k) in bt) || t > bt[file, k]) break
    if (k <= 3) {
      for (j = 3; j > k; j--) if ((file, j - 1) in bt) { bt[file, j] = bt[file, j - 1]; bd[file, j] = bd[file, j - 1] }
      bt[file, k] = t; bd[file, k] = d
    }
  }
}
END {
  head = ""; for (i = 1; i <= np; i++) head = head sprintf(" %8s", P[i])
  for (k = 1; k <= nw; k++) {
    w = wins[k]; f = frames[w]; l = lates[w] + 0
    printf "=== %s: %d frames, %d past the deadline (%.0f%%)\n", w, f, l, 100 * l / f
    printf "  ms         %s\n", head
    printf "  mean       "; for (i = 1; i <= np; i++) printf " %8.1f", sum[w, i] / f; print ""
    if (l) { printf "  mean late  "; for (i = 1; i <= np; i++) printf " %8.1f", lsum[w, i] / l; print "" }
    printf "  max        "; for (i = 1; i <= np; i++) printf " %8.1f", max[w, i]; print ""
  }
  if (nf) print "=== longest frames of the notification shade per file, ms"
  for (k = 1; k <= nf; k++) {
    file = files[k]; if (!sf[file]) continue
    s = ""; for (j = 1; j <= 3; j++) if ((file, j) in bt) s = s (j > 1 ? ", " : "") bd[file, j]
    printf "%s: %d frames, %d late; %s\n", file, sf[file], sl[file] + 0, s
  }
}
