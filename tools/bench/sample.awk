# Per-interval rates from the sampler, split into screen on / off.
BEGIN { FS = "|" }
/^#/ { next }
NF < 8 { next }   # a last line cut off when the sampler was stopped
{
  split($1, a, " "); up = a[1] + 0; bl = a[2] + 0
  n = split($2, c, " "); busy = c[1] + c[2] + c[3] + c[6] + c[7]; idle = c[4]; iow = c[5]
  split($3, f, " "); fr = (f[1] + f[2] + f[3] + f[4]) / 4000
  split($4, g, " "); gon = g[1] + 0; gtot = g[2] + 0
  m = split($5, v, " "); for (i = 1; i < m; i += 2) vm[v[i]] = v[i + 1] + 0
  split($6, d, " "); rsec = d[2] + 0; iot = d[5] + 0
  split($7, mm, " "); top = $8
  if (have) {
    dt = up - pup; if (dt <= 0) dt = 2
    tot = (busy - pbusy) + (idle - pidle) + (iow - piow); if (tot <= 0) tot = 1
    k = (bl > 0 && pbl > 0) ? "on" : "off"
    T[k] += dt; N[k]++
    B[k] += (busy - pbusy); I[k] += (iow - piow); TT[k] += tot
    AS[k] += vm["allocstall"] - pas; MF[k] += vm["pgmajfault"] - pmf; PI[k] += vm["pgpgin"] - ppi
    SI[k] += vm["pswpin"] - psi; SO[k] += vm["pswpout"] - pso
    DR[k] += (vm["pgsteal_direct_normal"] + vm["pgsteal_direct_high"]) - pdr
    IO[k] += iot - piot; RSEC[k] += rsec - prsec; FR[k] += fr * dt
    if (gtot > 0) { GO[k] += gon; GT[k] += gtot }
    if (k == "on") {
      emmc = 100 * (iot - piot) / (dt * 1000); cpu = 100 * (busy - pbusy) / tot
      if (emmc > 50) heavyio++
      if (vm["allocstall"] - pas > 0) stalled++
      if (vm["pgmajfault"] - pmf > 20 * dt) faulty++
      if (cpu > 75) cpubusy++
      if (fr < 1000) lowf++
      if (mm[1] + 0 < minfree || minfree == 0) minfree = mm[1] + 0
      apps[top] += dt
      A_io[top] += iot - piot; A_mf[top] += vm["pgmajfault"] - pmf; A_as[top] += vm["allocstall"] - pas; A_b[top] += busy - pbusy; A_t[top] += tot
    }
  }
  have = 1; pup = up; pbl = bl; pbusy = busy; pidle = idle; piow = iow
  pas = vm["allocstall"]; pmf = vm["pgmajfault"]; ppi = vm["pgpgin"]; psi = vm["pswpin"]; pso = vm["pswpout"]
  pdr = vm["pgsteal_direct_normal"] + vm["pgsteal_direct_high"]; piot = iot; prsec = rsec
}
END {
  for (k in T) {
    printf "screen %-3s: %5.0f s in %d readings\n", k, T[k], N[k]
    printf "   CPU busy %.0f%% of 4 cores, waiting for storage %.1f%%, mean frequency %.0f MHz\n", 100 * B[k] / TT[k], 100 * I[k] / TT[k], FR[k] / T[k]
    printf "   eMMC busy %.0f%% of the time, read %.1f MB/s\n", IO[k] / (T[k] * 10), RSEC[k] * 512 / 1e6 / T[k]
    printf "   major faults %.1f/s, direct reclaim stalls %.2f/s (%.0f pages/s), swap in %.0f pages/s, swap out %.0f pages/s\n", MF[k] / T[k], AS[k] / T[k], DR[k] / T[k], SI[k] / T[k], SO[k] / T[k]
    if (GT[k] > 0) printf "   GPU busy %.0f%%\n", 100 * GO[k] / GT[k]
  }
  if (N["on"] > 0) {
    printf "of the %d screen-on readings: eMMC over 50%% busy in %d, a reclaim stall in %d, over 20 major faults/s in %d, CPU over 75%% in %d, mean frequency under 1 GHz in %d; lowest free memory %d MB\n", N["on"], heavyio, stalled, faulty, cpubusy, lowf, minfree / 1024
    print "by foreground apps (seconds, eMMC busy %, major faults/s, stalls/s, CPU %):"
    for (t in apps) if (apps[t] >= 6) printf "   %4.0f s  emmc %3.0f%%  mf %5.1f  stalls %5.2f  cpu %3.0f%%  %s\n", apps[t], A_io[t] / (apps[t] * 10), A_mf[t] / apps[t], A_as[t] / apps[t], 100 * A_b[t] / A_t[t], substr(t, 1, 110)
  }
}
