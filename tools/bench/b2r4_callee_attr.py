# Copyright (C) 2026 Sacrappy
"""NATIVE batch 2, rescue4: where the time of a hot guest function goes, from an all-thread sample file (HOS_SAMPLE_ALL) and the build's HeyListen.map.
Addresses and counts only; nothing of the game is read or written.

  python b2r4_callee_attr.py callees <samples> <map> <guest hex>[,<guest hex>...]   the innermost guest function (its own x86 or a host helper under it) of every
                                                                                      sample that has the named function on its stack, waits removed
  python b2r4_callee_attr.py self    <samples> <map> <guest hex>[,...]              the all-sample count of the named functions and their parents
  python b2r4_callee_attr.py offsets <samples> <map> <guest hex> [bucket]           the leaf samples inside one function's x86 by offset (bucket 0x1000)

Sample line: `<n> <thread>|<leaf frame>;...;<root frame>` with `HeyListen.exe+<rva>` frames (tools of engine/scripts/prof.py: load_map, demangle).
A sample's ms = its share of the window; HOT40's "self ms" is the same count in the critical-path jobs. Reproduce:
  python -I b2r4_callee_attr.py callees E:/OOT/scratch-liftopt/lo0-fld.samples.txt <lo0>/HeyListen.map 8009bb80,801d99a0
"""
import bisect
import collections
import os
import sys

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "engine", "scripts"))
import prof  # noqa: E402

WAIT = ("spin_until_set", "sleep_away", "hos_slack_wait", "hos_cv_sleep", "mutex_lock", "hos_vcore_checkpoint", "hos_now_ns", "vc_acquire", "vc_free_for", "vc_cores")


class Names:
    def __init__(self, map_path):
        self.addrs, self.nm = prof.load_map(map_path, 0x140000000)
        self.cache = {}

    def __call__(self, frame):
        r = self.cache.get(frame)
        if r is None:
            mod, _, off = frame.rpartition("+")
            r = mod
            if mod == "HeyListen.exe":
                i = bisect.bisect_right(self.addrs, int(off, 16)) - 1
                r = prof.demangle(self.nm[i]) if i >= 0 else mod
            self.cache[frame] = r
        return r


def stacks(path, names):
    for line in open(path, errors="replace"):
        _, _, stack = line.rstrip("\n").partition("|")
        fr = [x for x in stack.split(";") if x and x[0] not in "@#"]
        if fr:
            yield fr, [names(f) for f in fr]


def main():
    mode, smp, mp = sys.argv[1:4]
    names = Names(mp)
    if mode == "callees":
        roots = sys.argv[4].split(",")
        res = {r: collections.Counter() for r in roots}
        helper = {r: collections.defaultdict(collections.Counter) for r in roots}
        for _, nn in stacks(smp, names):
            for r in roots:
                if "f_" + r not in nn:
                    continue
                hl = []
                first = None
                for x in nn:
                    if x.startswith("f_"):
                        first = x
                        break
                    hl.append(x)
                if any(w in h for h in hl for w in WAIT):
                    continue
                res[r][first] += 1
                helper[r][first][hl[0] if hl else "(code)"] += 1
        for r in roots:
            t = sum(res[r].values())
            print("==", r, "samples under it", t)
            for k, v in res[r].most_common(30):
                print("  ", k, v, "%.1f%%" % (100 * v / t), helper[r][k].most_common(3))
    elif mode == "self":
        want = {"f_" + x for x in sys.argv[4].split(",")}
        selfc = collections.Counter()
        par = collections.defaultdict(collections.Counter)
        for _, nn in stacks(smp, names):
            fs = [x for x in nn if x.startswith("f_")]
            if fs and fs[0] in want:
                selfc[fs[0]] += 1
                par[fs[0]][fs[1] if len(fs) > 1 else "-"] += 1
        for k, v in selfc.most_common():
            print(k, v, par[k].most_common(4))
    elif mode == "offsets":
        fn = sys.argv[4]
        bucket = int(sys.argv[5], 0) if len(sys.argv) > 5 else 0x1000
        i0 = [i for i, n in enumerate(names.nm) if prof.demangle(n) == "f_" + fn][0]
        base, size = names.addrs[i0], names.addrs[i0 + 1] - names.addrs[i0]
        cnt = collections.Counter()
        for fr, _ in stacks(smp, names):
            mod, _, off = fr[0].rpartition("+")
            if mod == "HeyListen.exe" and base <= int(off, 16) < base + size:
                cnt[(int(off, 16) - base) // bucket] += 1
        tot = sum(cnt.values())
        print("x86 size", hex(size), "leaf samples", tot)
        for b, v in sorted(cnt.items()):
            print(hex(b * bucket), v, "%.1f%%" % (100 * v / tot))


if __name__ == "__main__":
    main()
