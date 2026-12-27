# Copyright (C) 2026 Sacrappy
"""NATIVE batch 2, group g7: the ledger of a big guest function's spans between its call sites (addresses and counts only; the game's
text is read from the user's own image and never written).

  python b2g7_ledger.py 801d99a0 [--out docs/native-engine/b2-g7-ledger.tsv]

Needs capstone and the game's exeFS (OOT_EXEFS, as the nx2 tools). The function is swept as hot40's "guest insns" are (a linear CFG
walk from the entry; a tail call to another function entry stops it). Every `bl` and `blr` is a call site; a span is what lies between two of
them (the first from the entry, the last to the end). A span's class, by rule:
  G  glue: 12 instructions or fewer (argument set-up and result tests around a call)
  F  float block: 14 or more floating point instructions, no call inside (a pure-arithmetic stretch, loads and stores of 28-byte rows)
  S  holds an inline copy of the lazy pose accessor's combine block (the 24-operation translation sequence, hl/math/PoseSync.h)
  W  a loop (a backward branch inside the span) that is none of the above
  O  other straight-line or branching code, mostly pointer walks and flag tests
"""
import argparse, collections, os, re, sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "..", "engine", "nx2"))

# the 24-operation sequence of the accessor's translation block (hl/math/PoseSync.h), by mnemonic
TSIG = ("fmul fnmul fnmul fmadd fmadd fmsub fmadd fmadd fmadd fnmul fmsub fmsub fnmul fmul fmul fmadd fmadd fmsub fmadd fmsub fmadd fmsub "
        "fmsub fmsub").split()
BR = re.compile(r"^(b|b\.\w+|cbz|cbnz|tbz|tbnz)\s.*#0x([0-9a-f]+)$")


def sweep(entry):
    import capstone
    from capstone.arm64_const import ARM64_OP_IMM
    import kit
    import image as eden_image
    img = eden_image.EdenImage(kit.need_exefs())
    md = capstone.Cs(capstone.CS_ARCH_ARM64, capstone.CS_MODE_ARM)
    md.detail = True
    gen = os.environ.get("A64_FUNCS", "")
    starts = set()
    if gen and os.path.exists(gen):
        starts = set(int(x, 16) for x in re.findall(r"^void f_([0-9a-f]+)\(Ctx", open(gen, errors="replace").read(), re.M))
    seen, work = {}, [entry]
    while work:
        pc = work.pop()
        while pc not in seen:
            ins = next(md.disasm(img.word(pc).to_bytes(4, "little"), pc), None)
            if ins is None:
                seen[pc] = None
                break
            seen[pc] = ins
            m = ins.mnemonic
            tgt = None
            for op in ins.operands:
                if op.type == ARM64_OP_IMM and (m == "b" or m.startswith("b.") or m in ("cbz", "cbnz", "tbz", "tbnz")):
                    tgt = op.imm
            if m in ("ret", "br"):
                break
            if m == "b":
                if tgt is not None and tgt in starts and tgt != entry:
                    break
                if tgt is not None:
                    work.append(tgt)
                break
            if tgt is not None and (m.startswith("b.") or m in ("cbz", "cbnz", "tbz", "tbnz")):
                work.append(tgt)
            pc += 4
    return [(pc, "%s %s" % (i.mnemonic, i.op_str) if i else "??") for pc, i in sorted(seen.items())]


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("addr")
    ap.add_argument("--out", default="")
    a = ap.parse_args()
    ins = sweep(int(a.addr, 16))
    mn = [r.split()[0] for _, r in ins]
    calls = [pc for pc, r in ins if r.startswith("bl ") or r.startswith("blr")]
    copies = [ins[i][0] for i in range(len(ins) - len(TSIG)) if mn[i:i + len(TSIG)] == TSIG]
    spans, prev = [], ins[0][0]
    for c in calls:
        spans.append((prev, c))
        prev = c + 4
    spans.append((prev, ins[-1][0]))
    rows = []
    for lo, hi in spans:
        seg = [(pc, r) for pc, r in ins if lo <= pc <= hi]
        n = len(seg)
        fp = sum(1 for _, r in seg if r.split()[0].startswith("f") and r.split()[0] != "fmov")
        ld = sum(1 for _, r in seg if r.startswith("ld"))
        st = sum(1 for _, r in seg if r.startswith("st"))
        back = False
        for pc, r in seg:
            m = BR.match(r)
            if m and lo <= int(m.group(2), 16) <= pc:
                back = True
        if any(lo <= c <= hi for c in copies):
            k = "S"
        elif n <= 12:
            k = "G"
        elif fp >= 14:
            k = "F"
        elif back:
            k = "W"
        else:
            k = "O"
        rows.append((lo, hi, k, n, fp, ld, st, int(back)))
    tot, cnt = collections.Counter(), collections.Counter()
    for r in rows:
        cnt[r[2]] += 1
        tot[r[2]] += r[3]
    lines = ["# span ledger of f_%s: %d instructions, %d call sites, %d spans (b2g7_ledger.py)" % (a.addr, len(ins), len(calls), len(rows)),
             "# class: " + ", ".join("%s %d spans %d insns" % (k, cnt[k], tot[k]) for k in "GFSWO"),
             "# inline copies of the accessor's combine block at: " + " ".join("0x%x" % c for c in copies),
             "first\tlast\tclass\tinsns\tfp\tld\tst\tloop"]
    lines += ["0x%x\t0x%x\t%s\t%d\t%d\t%d\t%d\t%d" % r for r in rows]
    text = "\n".join(lines) + "\n"
    if a.out:
        open(a.out, "w", newline="\n").write(text)
    else:
        sys.stdout.write(text)


if __name__ == "__main__":
    main()
