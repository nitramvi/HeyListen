# Copyright (C) 2026 Sacrappy
"""FENCE1 (nx2/fences.py): the full fences the x86 memory model makes redundant, on hand-made finished C text.
Usage: python -I tests/test_fences.py"""
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "nx2"))
sys.path.insert(0, os.path.join(HERE, "..", "third_party", "a64-kit", "lift"))
import fences  # noqa: E402

HEAD = "void f_80001000(Ctx *__restrict A64_NOESC c) {"
B = "    recomp_barrier();"
SF = "    " + fences.SIGNAL
LOAD = "    x8_=recomp_load64(c,x0_ + 8);"
STORE = "    recomp_store64(c,x0_ + 16,(uint64_t)0);"
STORE_SP = "    recomp_stp64_sp(c,(_b+_o),x20_,x19_);"
CALL = "c->x[30] = 0x80001010ULL; c->x[0] = x0_; f_80002000(c);x0_ = c->x[0]; x8_ = c->x[8];"
LDADD = ("{ uint64_t _a = x9_; uint32_t *_p = (uint32_t *)A64_PTR(_a); uint32_t _o = __atomic_fetch_add(_p, (uint32_t)x10_, __ATOMIC_SEQ_CST); "
         "A64_MARK(_a, 4); x9_ = (uint64_t)_o; }")
CAS = ("{ uint64_t _a = x9_; uint32_t _e = (uint32_t)x1_; __atomic_compare_exchange_n((uint32_t *)A64_PTR(_a), &_e, (uint32_t)x2_, 0, "
       "__ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST); A64_MARK(_a, 4); x1_ = (uint64_t)_e; }")
STLR = "{ uint64_t _a = x9_; __atomic_store_n((uint32_t *)A64_PTR(_a), (uint32_t)x1_, __ATOMIC_SEQ_CST); A64_MARK(_a, 4); }"
RELSTORE = "{ uint64_t _a = x9_; __atomic_store_n((uint32_t *)A64_PTR(_a), (uint32_t)x1_, __ATOMIC_RELEASE); A64_MARK(_a, 4); }"
LDAR = "{ uint64_t _a = x9_; x1_ = (uint64_t)__atomic_load_n((uint32_t *)A64_PTR(_a), __ATOMIC_SEQ_CST); }"
ALU = "    { uint64_t _a=x8_, _b=1ULL; uint64_t _r=_a+_b; x8_=_r; }"
NL = chr(10)
POLL = "L_80001040:; A64_POLL(c);"
RET = "return;"


def run(body, a=1, b=1, c=1):
    os.environ["A64_FENCE_IDLE"] = str(a)
    os.environ["A64_FENCE_AFTER_LOCKED"] = str(b)
    os.environ["A64_FENCE_BEFORE_LOCKED"] = str(c)
    st = {}
    text = "\n".join([HEAD] + body + ["}", ""])
    out = fences.fence_text(text, st)
    lines = out.split("\n")[1:-2]
    assert len(lines) == len(body)
    return ["F" if ln == B else ("s" if ln == SF else "-") for ln in lines if ln in (B, SF)], out, st


def kinds(body, **kw):
    return "".join(run(body, **kw)[0])


def check():
    # entry is unknown: the first fence stays; with no store since it, the next ones go
    assert kinds([B, LOAD, B, ALU, B, RET]) == "Fss", kinds([B, LOAD, B, ALU, B, RET])
    assert kinds([B, LOAD, B, ALU, B, RET], a=0) == "FFF"                       # switch (a) off: nothing (b, c need a locked instruction)
    assert kinds([LOAD, B, RET]) == "F"                                         # a load alone: entry is DIRTY, the fence stays
    # a store: the fence after it stays, and so does the next one (the store is still unordered)
    assert kinds([B, STORE, B, LOAD, B, RET]) == "FFs"
    assert kinds([B, STORE_SP, B, RET]) == "FF"                                 # a stack store is a guest store too
    assert kinds([B, STORE, B, B, RET]) == "FFs"                                # (a fence clears: the second of two in a row goes)
    # calls, polls, unknown tokens are stores for the analysis
    assert kinds([B, CALL, B, RET]) == "FF"
    assert kinds([B, POLL, B, RET]) == "FF"
    assert kinds([B, "    x0_ = hl_unknown_thing(c, x0_);", B, RET]) == "FF"
    assert kinds([B, "    { uint64_t _x = 1; }", B, RET]) == "Fs"
    # the flag stores of a locked instruction's mark are not guest stores
    assert kinds([B, LDADD, B, RET], c=0) == "Fs"
    assert kinds([B, LDADD, B, RET], b=0, c=0) == "Fs"                           # (the locked instruction stores nothing pending: the state stays)
    assert kinds([B, STORE, LDADD, B, RET], b=0, c=0) == "FF"                    # (b) off: it is not a source either, the store before it stays pending
    assert kinds([B, STORE, LDADD, B, RET], c=0) == "Fs"                         # (b) on: drained
    # LDADD at the entry then a fence: (b) alone
    assert kinds([LDADD, B, LOAD, RET]) == "s"
    assert kinds([LDADD, B, LOAD, RET], b=0) == "F"
    assert kinds([CAS, B, RET]) == "s"
    assert kinds([STLR, B, RET]) == "s"                                          # STLR is an xchg
    assert kinds([RELSTORE, B, RET]) == "F"                                      # a release store is a plain mov: a store
    assert kinds([LDAR, B, RET]) == "F"                                          # an acquire load is a load: the entry state stays
    assert kinds([STORE, LDADD, B, RET]) == "s"                                  # the locked instruction drained the store before it
    assert kinds([LDADD, STORE, B, RET]) == "F"                                  # a store after it is pending again
    # joins
    two = [LOAD, "if (x8_ == 0) { goto L_80001100; }", STORE, "L_80001100:;", B, RET]
    assert kinds([B] + two) == "FF"                                              # one path stored: DIRTY at the join
    clean = [B, LOAD, "if (x8_ == 0) { goto L_80001100; }", LOAD, "L_80001100:;", B, RET]
    assert kinds(clean) == "Fs"                                                  # both paths clean
    # a loop whose body stores: the back edge brings DIRTY to the top
    loop = [B, "L_80001200:;", B, LOAD, STORE, "if (x8_ != 0) { goto L_80001200; }", RET]
    assert kinds(loop) == "FF", kinds(loop)
    loop2 = [B, "L_80001200:;", B, LOAD, "if (x8_ != 0) { goto L_80001200; }", RET]
    assert kinds(loop2) == "Fs", kinds(loop2)
    # a node that jumps back before the fence after a store on only the other path
    skip = [B, "if (x8_ == 0) { goto L_80001300; }", STORE, "goto L_80001400;", "L_80001300:;", B, "L_80001400:;", B, RET]
    assert kinds(skip) == "FsF", kinds(skip)
    # a fence on a line with a condition is not touched, and a locked instruction on one is no source
    assert kinds([B, "if (x8_ == 0) { recomp_barrier(); }", RET]) == "F"
    assert kinds(["if (x8_ == 0) " + LDADD, B, RET]) == "F"
    # (c): a fence before a locked instruction, only stores between
    assert kinds([STORE, B, STORE, LDADD, LOAD, RET]) == "s"
    assert kinds([STORE, B, LOAD, LDADD, RET]) == "F"                            # a load in between: kept
    assert kinds([STORE, B, STORE, LDADD, RET], c=0) == "F"                      # (c) off: kept
    assert kinds([STORE, B, ALU, STLR, RET]) == "s"
    assert kinds([STORE, B, ALU, RELSTORE, RET]) == "F"                          # a release store is not locked
    assert kinds([STORE, B, CALL, LDADD, RET]) == "F"                            # a call in between: it may load
    # every path must reach the locked instruction before a load
    both = [STORE, B, "if (x8_ == 0) { goto L_80001500; }", LDADD, "goto L_80001600;", "L_80001500:;", LOAD, "L_80001600:;", RET]
    assert kinds(both) == "F"
    both2 = [STORE, B, "if (x8_ == 0) { goto L_80001500; }", LDADD, "goto L_80001600;", "L_80001500:;", CAS, "L_80001600:;", RET]
    assert kinds(both2) == "s", kinds(both2)
    assert kinds([STORE, B, RET]) == "F"                                         # the function ends: what follows is unknown
    # an elided fence by (c) does not make the state CLEAN for (a): the second fence has a load before the locked instruction
    assert kinds([STORE, B, STORE, B, LOAD, LDADD, RET]) == "FF", kinds([STORE, B, STORE, B, LOAD, LDADD, RET])
    # two fences before a locked instruction: both go by (c) (stores only between them)
    assert kinds([STORE, B, STORE, B, LDADD, LOAD, RET]) == "ss"
    # shapes not followed: a label inside a block, a goto to an unknown label, a comment that does not close
    assert kinds([B, LOAD, B, "{ x8_ = 1;", "L_80001700:; x9_ = 2; }", RET]) == "FF"
    assert kinds([B, LOAD, B, "if (x8_ == 0) { goto L_8000ffff; }", RET]) == "FF"
    assert kinds([B, LOAD, "/* open", B, RET]) == "FF"
    # a multi-line block is one node: a store inside it counts for what follows
    blk = [B, "if (x8_ == 0) {", STORE, "}", B, RET]
    assert kinds(blk) == "FF", kinds(blk)
    # a gated function: the pass works on it and hl_gates' hash of its text does not change; the marker is the one hl_gates reads back
    import hl_gates
    assert hl_gates.ELIDED_FENCE == fences.SIGNAL
    gated = HEAD + NL + NL.join([B, LOAD, B, STORE, B, RET]) + NL + "}" + NL
    after = fences.fence_text(gated)
    assert after != gated and hl_gates.text_hash(after, "80001000") == hl_gates.text_hash(gated, "80001000")
    # running again changes nothing, and the text outside a function is not touched
    body = [B, LOAD, B, STORE, B, RET]
    _, out, _ = run(body)
    st = {}
    assert fences.fence_text(out, st) == out
    assert fences.fence_text("recomp_barrier();\nint x;\n") == "recomp_barrier();\nint x;\n"
    # all switches off: the text is the kit's, byte for byte
    _, out0, _ = run(body, 0, 0, 0)
    assert out0 == "\n".join([HEAD] + body + ["}", ""])
    # a bad value is refused
    os.environ["A64_FENCE_IDLE"] = "bogus"
    try:
        fences.fence_text("x")
    except SystemExit:
        pass
    else:
        raise AssertionError("A64_FENCE_IDLE=bogus accepted")
    for k in ("A64_FENCE_IDLE", "A64_FENCE_AFTER_LOCKED", "A64_FENCE_BEFORE_LOCKED"):
        os.environ.pop(k, None)
    print("test_fences: ok")


# ---- a path-by-path check of the analysis on random functions ----------------------------------------------------------------
def reference(kinds_, jumps, a, b, c, labelled=()):
    """the fences a straightforward search over (position, state) elides, for a function of one statement per node:
    kinds_[i] in S L U X F A (store, load, call, locked, fence, alu) or J (conditional goto jumps[i]) or G (goto) or R (return);
    a node falls through to i + 1 unless it is G or R"""
    n = len(kinds_)

    def succ(i):
        k = kinds_[i]
        if k == "R":
            return []
        out = []
        if k in ("J", "G"):
            out.append(jumps[i])
        if k != "G" and i + 1 < n:
            out.append(i + 1)
        return out
    fences = [i for i in range(n) if kinds_[i] == "F"]
    # (c): from the fence, is there a path to a load, a call or a way out of the function before a locked instruction?
    drop_c = set()
    if c:
        for f in fences:
            bad = False
            seen = set()
            stack = list(succ(f))
            if kinds_[f] == "F" and not succ(f):
                bad = True
            while stack and not bad:
                i = stack.pop()
                if i in seen:
                    continue
                seen.add(i)
                k = kinds_[i]
                if k == "X":
                    continue                      # (this path is fine)
                if k in ("L", "U", "R"):
                    bad = True
                    break
                nx = succ(i)
                if not nx:
                    bad = True
                    break
                stack.extend(nx)
            if not bad:
                drop_c.add(f)
    # (a) and (b): every (position, DIRTY?) the function can be in; a fence reached DIRTY stays
    live0 = {0}
    todo = [0]
    while todo:
        for j in succ(todo.pop()):
            if j not in live0:
                live0.add(j)
                todo.append(j)
    seeds = [(0, True)] + [(i, True) for i in sorted(labelled) if i not in live0]
    reach = set(seeds)
    stack = list(seeds)
    dirty_at = set()
    while stack:
        i, d = stack.pop()
        k = kinds_[i]
        if k == "F":
            if d:
                dirty_at.add(i)
            nd = d if (i in drop_c) else (False if a else d)
        elif k in ("S", "U"):
            nd = True
        elif k == "X":
            nd = False if b else d
        else:
            nd = d
        for j in succ(i):
            if (j, nd) not in reach:
                reach.add((j, nd))
                stack.append((j, nd))
    drop = set(drop_c)
    if a or b:
        seen_f = {i for i, _ in reach if kinds_[i] == "F"}
        for f in seen_f:
            if f not in dirty_at:
                drop.add(f)
    live = {i for i, _ in reach}   # (code nothing reaches is not compared: the pass keeps or drops it, it never runs)
    return {f for f in drop if kinds_[f] == "F" and f in live}, live


def render(kinds_, jumps):
    text = {"S": STORE, "L": LOAD, "U": "    x0_ = hl_unknown_thing(c, x0_);", "X": LDADD, "F": B, "A": ALU, "R": "    " + RET}
    labels = {j for i, j in jumps.items()}
    lines = []
    for i, k in enumerate(kinds_):
        if i in labels:
            lines.append("L_%08x:;" % (0x80002000 + i))
        if k == "J":
            lines.append("if (x8_ == 0) { goto L_%08x; }" % (0x80002000 + jumps[i]))
        elif k == "G":
            lines.append("goto L_%08x;" % (0x80002000 + jumps[i]))
        else:
            lines.append(text[k])
    return lines


def random_check(seed=1, count=3000):
    import random
    rnd = random.Random(seed)
    total = elided = 0
    for _ in range(count):
        n = rnd.randint(2, 11)
        ks = [rnd.choice("SLUXFFFAJG" if i < n - 1 else "R") for i in range(n)]
        ks[-1] = "R"
        jumps = {i: rnd.randrange(n) for i, k in enumerate(ks) if k in "JG"}
        # a label sits before its target node: the render puts it on its own node (a label line), which is an extra A-like node, so the reference
        # is run on the rendered function: rebuild kinds with the label nodes
        lines = render(ks, jumps)
        ks2 = []
        pos = {}
        tmp_jumps = {}
        k2 = []
        j2 = {}
        # rebuild the reference function from the lines
        idx_of_label = {}
        lab = set()
        for ln in lines:
            if ln.startswith("L_"):
                idx_of_label[ln.split(":")[0]] = len(k2)
                lab.add(len(k2))
                k2.append("A")
            elif ln.startswith("if (x8_"):
                j2[len(k2)] = ln.split("goto ")[1].split(";")[0]
                k2.append("J")
            elif ln.startswith("goto "):
                j2[len(k2)] = ln.split("goto ")[1].split(";")[0]
                k2.append("G")
            else:
                k2.append({STORE: "S", LOAD: "L", "    x0_ = hl_unknown_thing(c, x0_);": "U", LDADD: "X", B: "F", ALU: "A", "    " + RET: "R"}[ln])
        j2 = {i: idx_of_label[v] for i, v in j2.items()}
        for sw in ((1, 1, 1), (1, 0, 0), (1, 1, 0), (0, 1, 0), (0, 0, 1), (1, 0, 1), (0, 1, 1)):
            want, live = reference(k2, j2, *sw, labelled=lab)
            got, out, _ = run(lines, *sw)
            # (lines and k2 run in the same order)
            got_set = {i for i, g in enumerate(out.split(NL)[1:-2]) if g == SF and i in live}
            want_lines = {i for i in range(len(lines)) if k2[i] == "F" and i in want}
            assert got_set == want_lines, (seed, sw, k2, j2, sorted(got_set), sorted(want_lines))
            total += len(want_lines) if sw == (1, 1, 1) else 0
            elided += 1 if sw == (1, 1, 1) and want_lines else 0
    return total, elided


if __name__ == "__main__":
    check()
    t, e = random_check()
    print("test_fences: random functions ok (%d fences elided in %d functions)" % (t, e))
