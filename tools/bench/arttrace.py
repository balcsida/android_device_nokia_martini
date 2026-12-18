#!/usr/bin/env python3
"""Reads an ART method trace, as "am profile start [--sampling <us>] <process> <file>" writes it
(format "SLOW", version 3), and sums up where a thread spent its time. Times are in ms of wall
time unless said otherwise; with sampling every sample is attributed to the stack it saw.

usage: arttrace.py methods <trace> [--thread main] [--top 25] [--from s] [--to s] [--cpu]
           self time per method, inclusive time per method and the heaviest stacks
       arttrace.py busy <trace> [--min 100]
           each stretch in which the main thread was busy (not waiting for a message) for at
           least --min ms, with the deepest methods that cover 30% of it or more
       arttrace.py calls <trace> <method> [--min 80] [--depth 6] [--top 12] [--skip 0]
           each call of a method (matched by the end of "Class.method") on the main thread that
           took --min ms or more, with the time per path of the --depth frames below it (after
           skipping --skip frames)
       arttrace.py grep <trace> <text> [--top 6]
           the heaviest main thread stacks with a frame whose full class name contains <text>,
           from the message dispatch inwards
       arttrace.py owners <trace> [--parts 5]
           main thread busy time by the innermost SystemUI (or Compose, Shell, keyguard)
           package on the stack
"""
import collections
import struct
import sys

OWN = ("com.android.systemui", "com.android.compose", "com.android.wm.shell", "com.android.keyguard")
DISPATCH = ("Handler.dispatchMessage", "Choreographer.doCallbacks", "doTraversal")
IDLE = "MessageQueue.nativePollOnce"


def load(path):
    """-> threads {tid: name}, methods {id: (class, method)}, props, records [(tid, method, action, cpu_us, wall_us)]"""
    data = open(path, "rb").read()
    end = data.index(b"*end\n") + 5
    sect, threads, methods, props = None, {}, {}, {}
    for line in data[:end].decode("utf-8", "replace").splitlines():
        if line.startswith("*"):
            sect = line[1:]
        elif sect == "version" and "=" in line:
            k, v = line.split("=", 1)
            props[k] = v
        elif sect == "threads" and "\t" in line:
            tid, name = line.split("\t", 1)
            threads[int(tid)] = name
        elif sect == "methods" and "\t" in line:
            f = line.split("\t")
            methods[int(f[0], 16)] = (f[1], f[2] if len(f) > 2 else "?")
    b = data[end:]
    magic, ver, off = struct.unpack_from("<IHH", b, 0)
    if magic != 0x574F4C53:
        sys.exit("%s: not an ART method trace" % path)
    rsize = struct.unpack_from("<H", b, 16)[0] if ver >= 3 else 14
    clock = props.get("clock", "dual")
    recs = []
    for p in range(off, len(b) - rsize + 1, rsize):
        tid, mv = struct.unpack_from("<HI", b, p)
        if clock == "dual":
            cpu, wall = struct.unpack_from("<II", b, p + 6)
        else:
            cpu = wall = struct.unpack_from("<I", b, p + 6)[0]
        recs.append((tid, mv & ~3, mv & 3, cpu, wall))
    return threads, methods, props, recs


def short(m):
    cls, meth = m
    return "%s.%s" % (cls.split(".")[-1], meth)


def walk(recs, tid, cpu=False):
    """Yields (ms, stack, start, at, method, action) for each record of a thread: the time since
    the previous record, which belongs to the stack as it was (stack is the live list, use it
    at once), the times of the previous and of this record in s since the first one, and the
    event, which is applied to the stack after the yield."""
    stack, last, last_wall, t0 = [], None, None, None
    for t, m, act, c, w in recs:
        if t != tid:
            continue
        now = c if cpu else w
        if t0 is None:
            t0 = w
        ms = (now - last) / 1000.0 if last is not None and stack else 0.0
        start = ((last_wall if last_wall is not None else w) - t0) / 1e6
        yield ms, stack, start, (w - t0) / 1e6, m, act
        last, last_wall = now, w
        if act == 0:
            stack.append(m)
        elif stack and stack[-1] == m:
            stack.pop()
        elif m in stack:
            del stack[len(stack) - 1 - stack[::-1].index(m):]


def opt(args, name, default, kind=float):
    if name in args:
        i = args.index(name)
        v = kind(args[i + 1])
        del args[i:i + 2]
        return v
    return default


def thread_id(threads, want):
    tids = [t for t, n in threads.items() if n == want or str(t) == want]
    if not tids:
        sys.exit("no thread %s (threads: %s)" % (want, ", ".join(sorted(set(threads.values()))[:20])))
    return tids[0]


def cmd_methods(path, args):
    want = opt(args, "--thread", "main", str)
    top = opt(args, "--top", 25, int)
    t_from, t_to = opt(args, "--from", -1.0), opt(args, "--to", 1e18)
    cpu = "--cpu" in args
    threads, methods, props, recs = load(path)
    print("trace:", {k: props[k] for k in ("clock", "elapsed-time-usec", "num-method-calls", "pid", "data-file-overflow") if k in props})
    count = collections.Counter(r[0] for r in recs)
    print("threads (records):", ", ".join("%d:%s(%d)" % (t, threads.get(t, "?"), count[t]) for t in sorted(count, key=lambda t: -count[t])[:15]))
    tid = thread_id(threads, want)
    selfc, inc, stacks = collections.Counter(), collections.Counter(), collections.Counter()
    for ms, stack, start, at, m, act in walk(recs, tid, cpu):
        if ms <= 0 or not t_from <= start <= t_to:
            continue
        names = [short(methods.get(x, ("?", hex(x)))) for x in stack]
        selfc[names[-1]] += ms
        for n in set(names):
            inc[n] += ms
        stacks[" < ".join(reversed(names[-8:]))] += ms
    print("thread %d %s: %.0f ms of %s time" % (tid, threads[tid], sum(selfc.values()), "CPU" if cpu else "wall"))
    print("-- self (innermost frame)")
    for k, v in selfc.most_common(top):
        print("%9.1f  %s" % (v, k))
    print("-- inclusive")
    for k, v in inc.most_common(top):
        print("%9.1f  %s" % (v, k))
    print("-- stacks (innermost first, 8 frames)")
    for k, v in stacks.most_common(top):
        print("%9.1f  %s" % (v, k[:400]))


def cmd_busy(path, args):
    lim = opt(args, "--min", 100.0)
    threads, methods, props, recs = load(path)
    tid = thread_id(threads, "main")
    cur, eps = None, []
    for ms, stack, start, at, m, act in walk(recs, tid):
        if not stack:
            continue
        names = [short(methods.get(x, ("?", hex(x)))) for x in stack]
        if names[-1] == IDLE:
            if cur:
                eps.append(cur)
                cur = None
            continue
        if cur is None:
            cur = [start, 0.0, collections.Counter(), {}]
        cur[1] += ms
        deepest = {n: i for i, n in enumerate(names)}  # a recursive method counts once
        for n, i in deepest.items():
            cur[2][n] += ms
            cur[3][n] = max(cur[3].get(n, 0), i)
    if cur:
        eps.append(cur)
    for start, dur, inc, depth in eps:
        if dur < lim:
            continue
        cand = sorted(((depth[n], n, v) for n, v in inc.items() if v >= 0.3 * dur), reverse=True)[:4]
        print("@%6.2fs %5.0f ms | %s" % (start, dur, " <- ".join("%s %.0f" % (n, v) for _, n, v in cand)))


def cmd_calls(path, args):
    if not args:
        sys.exit(__doc__)
    target = args.pop(0)
    lim = opt(args, "--min", 80.0)
    depth, top, skip = opt(args, "--depth", 6, int), opt(args, "--top", 12, int), opt(args, "--skip", 0, int)
    threads, methods, props, recs = load(path)
    tid = thread_id(threads, "main")
    cur, calls = None, []
    for ms, stack, start, at, m, act in walk(recs, tid):
        if cur is not None and ms > 0:
            names = [short(methods.get(x, ("?", hex(x)))) for x in stack]
            i = cur[1] + 1 + skip
            cur[2][" > ".join(names[i:i + depth]) or "(self)"] += ms
        # the event is applied to the stack after this: look at the stack as it will be
        if act == 0 and cur is None and short(methods.get(m, ("?", "?"))).endswith(target):
            cur = [at, len(stack), collections.Counter(), 0.0]
        elif act != 0 and cur is not None:
            if stack and stack[-1] == m:
                left = len(stack) - 1
            elif m in stack:
                left = len(stack) - 1 - stack[::-1].index(m)
            else:
                left = len(stack)
            if left <= cur[1]:
                cur[3] = sum(cur[2].values())
                calls.append(cur)
                cur = None
    for start, _, acc, dur in calls:
        if dur < lim:
            continue
        print("\n@%7.2fs %s %.0f ms" % (start, target, dur))
        for k, v in acc.most_common(top):
            print("  %6.1f  %s" % (v, k))


def cmd_grep(path, args):
    if not args:
        sys.exit(__doc__)
    sub = args.pop(0)
    top = opt(args, "--top", 6, int)
    threads, methods, props, recs = load(path)
    tid = thread_id(threads, "main")
    acc, when = collections.Counter(), collections.defaultdict(set)
    for ms, stack, start, at, m, act in walk(recs, tid):
        if ms <= 0:
            continue
        names = ["%s.%s" % methods.get(x, ("?", "?")) for x in stack]
        idx = [i for i, n in enumerate(names) if sub in n]
        if not idx:
            continue
        s = next((i for i, n in enumerate(names) if n.endswith(DISPATCH)), 0)
        key = " > ".join(n.replace("com.android.systemui.", "sysui.").replace("com.android.", "") for n in names[s:idx[0] + 3][-14:])
        acc[key] += ms
        when[key].add(round(start, 1))
    print("%.0f ms with %s on the stack" % (sum(acc.values()), sub))
    for k, v in acc.most_common(top):
        print("\n%6.0f ms  at %s s\n   %s" % (v, sorted(when[k])[:8], k))


def cmd_owners(path, args):
    parts = opt(args, "--parts", 5, int)
    threads, methods, props, recs = load(path)
    tid = thread_id(threads, "main")
    own, comp, busy = collections.Counter(), 0.0, 0.0
    for ms, stack, start, at, m, act in walk(recs, tid):
        if ms <= 0:
            continue
        names = [methods.get(x, ("?", "?")) for x in stack]
        if names[-1][1] == "nativePollOnce":
            continue
        busy += ms
        o = "(framework only)"
        for cls, _ in reversed(names):
            if cls.startswith(OWN):
                o = ".".join(cls.split("$")[0].split(".")[:parts])
                break
        own[o] += ms
        if any(cls.startswith("androidx.compose") for cls, _ in names):
            comp += ms
    print("main thread busy %.0f ms; with an androidx.compose frame on the stack: %.0f ms (%.0f%%)" % (busy, comp, 100 * comp / max(busy, 1)))
    for k, v in own.most_common(25):
        print("%8.0f ms %5.1f%%  %s" % (v, 100 * v / max(busy, 1), k))


def main():
    cmds = {"methods": cmd_methods, "busy": cmd_busy, "calls": cmd_calls, "grep": cmd_grep, "owners": cmd_owners}
    if len(sys.argv) < 3 or sys.argv[1] not in cmds:
        sys.exit(__doc__)
    cmds[sys.argv[1]](sys.argv[2], sys.argv[3:])


if __name__ == "__main__":
    main()
