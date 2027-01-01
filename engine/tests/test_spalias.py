# Copyright (C) 2026 Sacrappy
"""nx2/spalias.py (A64_SP_ALIAS): the page marks of stores through a register that provably holds an address in the function's own frame.

python -I -B tests/test_spalias.py

Hand-made sequences in the lift's own text (what is kept, dropped, joined, called over, bounded by a counted loop, or unbounded), then a
fuzz: random functions with a frame, derived registers, counted loops, diamonds, calls and stores are run by a small interpreter of that
text; every store the pass drops the mark of must, on every run, write inside [SP now, SP at entry) -- the proof, checked against what
the code really did. NO game code: the programs are generated.
"""
import os
import random
import re
import sys
import unittest
from unittest import mock

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path[:0] = [os.path.join(ROOT, "third_party", "a64-kit", d) for d in ("lift", "tools")] + [os.path.join(ROOT, "nx2")]
import a64_lift  # noqa: E402
import markalias  # noqa: E402
import spalias  # noqa: E402

HEAD = "void f_80000000(Ctx *__restrict A64_NOESC c) {"
M64 = (1 << 64) - 1
SIZES = {"store8": 1, "store16": 2, "store32": 4, "store64": 8, "stp32": 8, "stp64": 16}
FLAGS = "{ uint64_t _fa=(_a),_fb=(_b),_fr=(_r); fz_=(_fr==0);    }"


def add(d, s, k, sub=False, flags=False):
    return "    { uint64_t _a=c->x[%d], _b=%dULL; uint64_t _r=_a%s_b; c->x[%d]=_r;%s }" % (
        s, k, "-" if sub else "+", d, " " + FLAGS if flags else "")


def cmp_(r, k):
    return "    { uint64_t _a=c->x[%d], _b=%dULL; uint64_t _r=_a-_b; %s }" % (r, k, FLAGS)


def addr(d, a, m, sh=0, sub=False):
    return "    { uint64_t _a=c->x[%d],_b=((c->x[%d]) << %d),_r=_a%s_b; c->x[%d]=_r; }" % (a, m, sh, "-" if sub else "+", d)


def const(d, v):
    return "    c->x[%d] = 0x%xULL;" % (d, v & M64)


def mov(d, s):
    return "    { uint64_t _r = ((uint64_t)0 | ((c->x[%d]) << 0)); c->x[%d] = _r; }" % (s, d)


def load(d, b=19, k=0):
    return "    c->x[%d]=recomp_load64(c,c->x[%d] + %d);" % (d, b, k)


def store(kind, base, off, form=0):
    if form == 0:
        return "    recomp_%s(c,c->x[%d] + %d,c->x[1]);" % (kind, base, off)
    if form == 1 and off >= 0:
        return "    recomp_%s(c,(c->x[%d]+%dULL),c->x[1]);" % (kind, base, off)
    if kind.startswith("stp"):
        return "    { uint64_t _b=c->x[%d]; int64_t _o=%d; recomp_%s(c,(_b+_o),c->x[1],c->x[2]); }" % (base, off, kind)
    return "    { uint64_t _b=c->x[%d]; int64_t _o=%d; recomp_%s(c,(_b+_o),c->x[1]); }" % (base, off, kind)


def prologue(f):
    return "    { uint64_t _b=c->x[31]; int64_t _o=-%d; recomp_stp64_sp(c,(_b+_o),c->x[29],c->x[30]); c->x[31]=_b+_o; }" % f


def sub_sp(f):
    return add(31, 31, f, sub=True)


def add_sp(f):
    return add(31, 31, f)


def call(addr_=0x80001000):
    return "    c->x[30] = 0x80000040ULL; f_%x(c);" % addr_


def label(n):
    return "L_%x:; A64_POLL(c);" % n


def goto(n):
    return "goto L_%x;" % n


def br_nz(n):
    return "if (!fz_) { goto L_%x; }" % n


def br_z(n):
    return "if (fz_) { goto L_%x; }" % n


def run(body, stats=None):
    text = "\n".join((HEAD,) + tuple(body) + ("}",))
    return spalias.alias_text(text, stats).split("\n")[1:-1]


def kept(line):
    return "_sp(" not in line and "recomp_st" in line


class Hand(unittest.TestCase):
    def test_a_frame_register_in_straight_code(self):
        out = run([sub_sp(512), add(9, 31, 64), store("store64", 9, 8), store("stp64", 9, 16, 2), store("store8", 9, 0, 1)])
        self.assertTrue(all("_sp(" in x for x in out[2:]), out)

    def test_outside_the_frame_keeps_the_mark(self):
        for off in (448, 449, 1000, -65):
            out = run([sub_sp(512), add(9, 31, 64), store("store64", 9, off)])
            self.assertTrue(kept(out[2]), (off, out))
        for off in (440, -64, 0):
            out = run([sub_sp(512), add(9, 31, 64), store("store64", 9, off)])
            self.assertIn("_sp(", out[2], off)

    def test_the_last_byte_of_the_frame(self):
        out = run([sub_sp(512), add(9, 31, 504), store("store64", 9, 0), add(10, 31, 505), store("store64", 10, 0)])
        self.assertIn("_sp(", out[2])
        self.assertTrue(kept(out[4]))

    def test_above_the_entry_sp_and_below_sp_keep_the_mark(self):
        out = run([sub_sp(512), add(9, 31, 512), store("store8", 9, 0), add(10, 31, 0), store("store8", 10, -1)])
        self.assertTrue(kept(out[2]) and kept(out[4]), out)

    def test_unknown_and_loaded_registers_keep_the_mark(self):
        out = run([sub_sp(512), load(9), store("store64", 9, 8), store("store64", 19, 8)])
        self.assertTrue(kept(out[2]) and kept(out[3]))

    def test_sp_not_known_keeps_everything(self):
        out = run([sub_sp(512), add(9, 31, 64), addr(31, 31, 8), add(10, 31, 0), store("store64", 9, 8), store("store64", 10, 8)])
        self.assertTrue(kept(out[4]) and kept(out[5]), out)

    def test_a_join_that_disagrees_keeps_the_mark(self):
        body = [sub_sp(512), load(8), add(9, 31, 64), "if (c->x[8] != 0) { goto L_10; }", add(9, 31, 4000), label(0x10),
                store("store64", 9, 8)]
        out = run(body)
        self.assertTrue(kept(out[6]), out)

    def test_a_join_of_two_frame_values_is_an_interval(self):
        body = [sub_sp(512), load(8), add(9, 31, 64), "if (c->x[8] != 0) { goto L_10; }", add(9, 31, 128), label(0x10),
                store("store64", 9, 8)]
        out = run(body)
        self.assertIn("_sp(", out[6], out)

    def test_a_call_clobbers_scratch_registers_not_callee_saved(self):
        body = [sub_sp(512), add(9, 31, 64), add(20, 31, 64), call(), store("store64", 9, 8), store("store64", 20, 8)]
        out = run(body)
        self.assertTrue(kept(out[4]), out)
        self.assertIn("_sp(", out[5], out)

    def test_a_loaded_callee_saved_register_is_unknown(self):
        body = [sub_sp(512), add(20, 31, 64), call(), load(20), store("store64", 20, 8)]
        self.assertTrue(kept(run(body)[4]))

    def test_unknown_helpers_clobber_everything(self):
        body = [sub_sp(512), add(20, 31, 64), "    hos_something(c);", store("store64", 20, 8)]
        self.assertTrue(kept(run(body)[3]))

    def test_pre_and_post_index_forms(self):
        body = [prologue(160), add(9, 31, 16), store("store64", 9, 0)]
        out = run(body)
        self.assertIn("_sp(", out[2], out)

    def test_counted_loop_bounds_the_index(self):
        # x8 from -1848 to 0 by 168, records of 168 bytes at sp+392
        body = [sub_sp(2496), add(9, 31, 392), const(8, -1848), label(0x20), addr(12, 9, 8), add(8, 8, 168, flags=True),
                store("store64", 12, 1848), store("store64", 12, 2008), store("store8", 12, 1875), br_nz(0x20)]
        out = run(body)
        for k in (6, 7, 8):
            self.assertIn("_sp(", out[k], out)

    def test_counted_loop_that_runs_past_the_frame_keeps_the_mark(self):
        body = [sub_sp(2496), add(9, 31, 392), const(8, -1848), label(0x20), addr(12, 9, 8), add(8, 8, 168, flags=True),
                store("store64", 12, 1848), store("store64", 12, 2400), br_nz(0x20)]
        out = run(body)
        self.assertIn("_sp(", out[6], out)
        self.assertTrue(kept(out[7]), out)

    def test_unbounded_index_keeps_the_mark(self):
        body = [sub_sp(2496), add(9, 31, 392), load(8), label(0x20), addr(12, 9, 8), add(8, 8, 168, flags=True),
                store("store64", 12, 0), br_nz(0x20)]
        self.assertTrue(kept(run(body)[6]))

    def test_loop_whose_counter_misses_zero_is_not_bounded(self):
        # -1850 + 168 k never reaches 0: the exit never comes, the interval never ends
        body = [sub_sp(2496), add(9, 31, 392), const(8, -1850), label(0x20), addr(12, 9, 8), add(8, 8, 168, flags=True),
                store("store64", 12, 1848), br_nz(0x20)]
        self.assertTrue(kept(run(body)[6]))

    def test_a_counter_written_in_the_loop_by_something_else_is_unknown(self):
        body = [sub_sp(2496), add(9, 31, 392), const(8, -1848), label(0x20), addr(12, 9, 8), load(8),
                add(8, 8, 168, flags=True), store("store64", 12, 1848), br_nz(0x20)]
        self.assertTrue(kept(run(body)[7]))

    def test_cbnz_loop_with_an_index_recomputed_from_the_counter(self):
        body = [sub_sp(512), add(9, 31, 16), const(8, 10), label(0x20), addr(12, 9, 8, 3), store("store8", 12, 0), add(8, 8, 1, sub=True),
                "if (c->x[8] != 0) { goto L_20; }"]
        self.assertIn("_sp(", run(body)[5])    # x12 = sp + 16 + 8 k, 1 <= k <= 10: 24 .. 96 < 512
        body[2] = const(8, 100)
        self.assertTrue(kept(run(body)[5]))    # 16 + 800 > 512: the loop runs past the frame

    def test_a_pointer_that_bumps_each_iteration_is_not_proven(self):
        # (the dataflow keeps no relation between the counter and the pointer: the pointer's interval grows until it is given up)
        body = [sub_sp(512), add(9, 31, 16), const(8, 10), label(0x20), store("store8", 9, 0), add(9, 9, 8), add(8, 8, 1, sub=True),
                "if (c->x[8] != 0) { goto L_20; }"]
        self.assertTrue(kept(run(body)[4]))

    def test_cmp_against_a_constant_refines_the_register(self):
        body = [sub_sp(512), add(9, 31, 16), const(8, 0), label(0x20), addr(12, 9, 8, 3), store("store8", 12, 0), add(8, 8, 1), cmp_(8, 10),
                br_nz(0x20)]
        self.assertIn("_sp(", run(body)[5])    # x8 in 0..9 at the store: x12 = 16 .. 88 above sp

    def test_the_group_mark_goes_when_its_span_is_in_the_frame(self):
        body = [sub_sp(512), add(9, 31, 64), store("store64_sp", 9, 0), "    A64_MARK((c->x[9] + (uint64_t)(int64_t)(0)), 64);",
                "    A64_MARK((c->x[9] + (uint64_t)(int64_t)(440)), 64);"]
        out = run(body)
        self.assertEqual(len(out), len(body) - 1, out)
        self.assertIn("(440)", out[-1])

    def test_hand_text_is_idempotent_and_switchable(self):
        body = [sub_sp(512), add(9, 31, 64), store("store64", 9, 8)]
        once = run(body)
        self.assertEqual(run(once), once)
        with mock.patch.dict(os.environ, {"A64_SP_ALIAS": "0"}):
            self.assertEqual(run(body), body)
        with mock.patch.dict(os.environ, {"A64_MARK_STACK": "1"}):
            self.assertEqual(run(body), body)

    def test_local_register_functions_and_held_functions_are_left_alone(self):
        text = "\n".join((HEAD, "    x8_ = c->x[8];", sub_sp(512), add(9, 31, 64), store("store64", 9, 8), "}"))
        self.assertEqual(spalias.alias_text(text), text)
        text = "\n".join((HEAD, sub_sp(512), add(9, 31, 64), store("store64", 9, 8), "}"))
        self.assertNotEqual(spalias.alias_text(text), text)
        with mock.patch.object(markalias, "_held", [{"f_80000000"}]):
            self.assertEqual(spalias.alias_text(text), text)

    def test_a_goto_into_a_block_is_not_followed(self):
        body = [sub_sp(512), add(9, 31, 64), "if (c->x[3]) {", "    goto L_10;", "}", label(0x10), store("store64", 9, 8)]
        self.assertTrue(kept(run(body)[6]))

    def test_conditional_block_writes_are_joined(self):
        body = [sub_sp(512), add(9, 31, 64), "if (c->x[3]) {", add(9, 31, 4000), "}", store("store64", 9, 8)]
        self.assertTrue(kept(run(body)[5]))
        body = [sub_sp(512), add(9, 31, 64), "if (c->x[3]) {", add(9, 31, 128), "}", store("store64", 9, 8)]
        self.assertIn("_sp(", run(body)[5])

    def test_code_after_an_unconditional_branch_does_not_join_back(self):
        body = [sub_sp(512), add(9, 31, 64), "if (c->x[3] != 0) { goto L_10; }", add(9, 31, 4000), goto(0x30), label(0x10),
                store("store64", 9, 8), label(0x30), "return;"]
        out = run(body)
        self.assertIn("_sp(", out[6], out)

    def test_the_stats(self):
        st = {}
        run([sub_sp(512), add(9, 31, 64), store("store64", 9, 8), store("store64", 19, 8), "    A64_MARK((c->x[9] + (uint64_t)(int64_t)(0)), 8);"], st)
        self.assertEqual((st["stores_dropped"], st["marks_dropped"]), (1, 1))


# ---- the fuzz: an interpreter of the same text

class Run(Exception):
    pass


def execute(lines, seed, entry_sp=0x7000_0000_0000, steps=4000):
    """{line index: [(address, size, sp now)]} for the stores and group marks the text executes"""
    rnd = random.Random(seed)
    x = [rnd.getrandbits(64) for _ in range(32)]
    x[31] = entry_sp
    labels = {}
    for i, line in enumerate(lines):
        m = re.match(r"(L_[0-9a-f]+):", line)
        if m:
            labels[m.group(1)] = i
    z = 0
    seen = {}
    pc = 1
    n = 0
    while pc < len(lines) - 1:
        n += 1
        if n > steps:
            raise Run()
        line = lines[pc].strip()
        nxt = pc + 1
        m = re.match(r"(L_[0-9a-f]+):", line)
        if m:
            pass
        elif line == "return;":
            break
        elif re.match(r"goto (L_[0-9a-f]+);\Z", line):
            nxt = labels[line[5:-1]]
        elif re.match(r"if \(!?fz_\) \{ goto (L_[0-9a-f]+); \}\Z", line):
            neg = "(!" in line
            if (z == 0) if neg else (z != 0):
                nxt = labels[re.search(r"goto (L_[0-9a-f]+)", line).group(1)]
        elif re.match(r"if \(c->x\[(\d+)\] != 0\) \{ goto (L_[0-9a-f]+); \}\Z", line):
            m = re.match(r"if \(c->x\[(\d+)\] != 0\) \{ goto (L_[0-9a-f]+); \}\Z", line)
            if x[int(m.group(1))]:
                nxt = labels[m.group(2)]
        elif "f_" in line and "(c);" in line:
            for r in list(range(19)) + [30]:
                x[r] = rnd.getrandbits(64)
        elif "hos_" in line:
            x[:] = [rnd.getrandbits(64) for _ in range(32)]
        else:
            m = re.match(r"\{ uint64_t _a=c->x\[(\d+)\], _b=(\d+)ULL; uint64_t _r=_a([+-])_b; (?:c->x\[(\d+)\]=_r; )?(\{ uint64_t _fa=.*\} )?\}\Z", line)
            if m:
                b, k = x[int(m.group(1))], int(m.group(2))
                r = (b + k if m.group(3) == "+" else b - k) & M64
                if m.group(4):
                    x[int(m.group(4))] = r
                if m.group(5):
                    z = int(r == 0)
            else:
                m = re.match(r"\{ uint64_t _a=c->x\[(\d+)\],_b=\(\(c->x\[(\d+)\]\) << (\d+)\),_r=_a([+-])_b; c->x\[(\d+)\]=_r; \}\Z", line)
                if m:
                    b = (x[int(m.group(2))] << int(m.group(3))) & M64
                    a = x[int(m.group(1))]
                    x[int(m.group(5))] = (a + b if m.group(4) == "+" else a - b) & M64
                else:
                    m = re.match(r"c->x\[(\d+)\] = 0x([0-9a-f]+)ULL;\Z", line)
                    mv = re.match(r"\{ uint64_t _r = \(\(uint64_t\)0 \| \(\(c->x\[(\d+)\]\) << 0\)\); c->x\[(\d+)\] = _r; \}\Z", line)
                    mk = re.match(r"c->x\[(\d+)\] &= 0xFFFFFFFFULL;\Z", line)
                    if m:
                        x[int(m.group(1))] = int(m.group(2), 16)
                    elif mv:
                        x[int(mv.group(2))] = x[int(mv.group(1))]
                    elif mk:
                        x[int(mk.group(1))] &= 0xFFFFFFFF
                    else:
                        m = re.match(r"c->x\[(\d+)\]=recomp_load64\(c,.*\);\Z", line)
                        if m:
                            x[int(m.group(1))] = rnd.getrandbits(64)
                        else:
                            m = re.match(r"\{ uint64_t _b=c->x\[31\]; int64_t _o=(-\d+); recomp_stp64_sp\(c,\(_b\+_o\),c->x\[29\],c->x\[30\]\); c->x\[31\]=_b\+_o; \}\Z", line)
                            if m:
                                x[31] = (x[31] + int(m.group(1))) & M64
                            else:
                                s = store_of(line, x)
                                if s is None:
                                    m = re.match(r"A64_MARK\(\(c->x\[(\d+)\] \+ \(uint64_t\)\(int64_t\)\((-?\d+)\)\), (\d+)\);\Z", line)
                                    if m:
                                        s = ((x[int(m.group(1))] + int(m.group(2))) & M64, int(m.group(3)))
                                    else:
                                        raise AssertionError("fuzz interpreter: " + line)
                                seen.setdefault(pc, []).append((s[0], s[1], x[31]))
        pc = nxt
    return seen


def store_of(line, x):
    m = re.match(r"recomp_(\w+?)(?:_sp)?\(c,c->x\[(\d+)\] \+ (-?\d+),", line)
    if m:
        return (x[int(m.group(2))] + int(m.group(3))) & M64, SIZES[m.group(1)]
    m = re.match(r"recomp_(\w+?)(?:_sp)?\(c,\(c->x\[(\d+)\]\+(\d+)ULL\),", line)
    if m:
        return (x[int(m.group(2))] + int(m.group(3))) & M64, SIZES[m.group(1)]
    m = re.match(r"\{ uint64_t _b=c->x\[(\d+)\]; int64_t _o=(-?\d+); recomp_(\w+?)(?:_sp)?\(c,\(_b\+_o\),", line)
    if m:
        return (x[int(m.group(1))] + int(m.group(2))) & M64, SIZES[m.group(3)]
    return None


def program(rnd):
    """a random function: a frame, derived registers, straight runs, counted loops, diamonds, calls, stores near the frame's edges"""
    f = rnd.choice([256, 512, 1024, 2496])
    out = [rnd.choice([sub_sp(f), prologue(f)])]
    regs = [9, 10, 11, 12, 13, 20, 21, 22]
    nl = [0x100]

    def fresh():
        nl[0] += 0x10
        return nl[0]

    def derive(d=None):
        d = d or rnd.choice(regs)
        kind = rnd.choice(["sp", "sp", "chain", "mov", "load", "const", "addr"])
        if kind == "sp":
            return [add(d, 31, rnd.randrange(0, f + 32, 8))]
        if kind == "chain":
            return [add(d, rnd.choice(regs), rnd.randrange(0, 600, 8), sub=rnd.random() < 0.3)]
        if kind == "mov":
            return [mov(d, rnd.choice(regs))]
        if kind == "load":
            return [load(d)]
        if kind == "const":
            return [const(d, rnd.choice([0, 8, 168, -1848, -64, 4096, 0xfffffffffffff8c8])), "    c->x[%d] &= 0xFFFFFFFFULL;" % d] \
                if rnd.random() < 0.3 else [const(d, rnd.choice([0, 8, 168, -1848, -64, 4096]))]
        return [addr(d, rnd.choice(regs), rnd.choice(regs), rnd.choice([0, 0, 1, 3]), sub=rnd.random() < 0.2)]

    def stores():
        res = []
        for _ in range(rnd.randrange(1, 4)):
            base = rnd.choice(regs + [31])
            kind = rnd.choice(list(SIZES))
            res.append(store(kind, base, rnd.choice([-8, 0, 0, 8, 16, 24, 100, 400, 1000, f - 8, f, f + 8]), rnd.choice([0, 0, 1, 2])))
        if rnd.random() < 0.2:
            res.append("    A64_MARK((c->x[%d] + (uint64_t)(int64_t)(%d)), %d);" % (rnd.choice(regs), rnd.choice([0, 8, 64, 500]), rnd.choice([8, 64, 300])))
        return res

    for _ in range(rnd.randrange(3, 9)):
        seg = rnd.choice(["run", "run", "loop", "diamond", "call", "cloop", "hos"])
        if seg == "run":
            for _ in range(rnd.randrange(1, 4)):
                out += derive()
            out += stores()
        elif seg == "loop":     # counted: x8 from -k*step to 0 by step, with an index register derived from it
            step = rnd.choice([8, 16, 168])
            k = rnd.randrange(1, 14)
            n = fresh()
            out += derive(9) + [const(8, -k * step), label(n), addr(12, 9, 8, rnd.choice([0, 0, 1])),
                                add(8, 8, step, flags=True)]
            out += stores()
            if rnd.random() < 0.5:
                out += derive()
            out.append(br_nz(n))
        elif seg == "cloop":    # counted down with cbnz-like branch
            n = fresh()
            out += [const(8, rnd.randrange(1, 12)), label(n)] + stores() + [add(rnd.choice(regs), rnd.choice(regs), rnd.choice([8, 16])),
                                                                          add(8, 8, 1, sub=True), "if (c->x[8] != 0) { goto L_%x; }" % n]
        elif seg == "diamond":
            n = fresh()
            out += [load(3), "if (c->x[3] != 0) { goto L_%x; }" % n] + derive() + stores() + [label(n)] + stores()
        elif seg == "call":
            out += derive() + [call()] + stores()
        else:
            out += [add(rnd.choice([9, 20]), 31, 64), "    hos_x(c);"] + stores()
    out += [add_sp(f), "return;"]
    return out


class Fuzz(unittest.TestCase):
    def test_every_dropped_store_lies_in_the_frame(self):
        total = dropped = 0
        for seed in range(400):
            rnd = random.Random(seed)
            body = program(rnd)
            before = [HEAD] + body + ["}"]
            after = spalias.alias_text("\n".join(before)).split("\n")
            self.assertEqual(spalias.alias_text("\n".join(after)), "\n".join(after), seed)
            # line numbers shift where a mark line went: match them up by walking both
            pairs = []
            j = 0
            for i, line in enumerate(before):
                if j < len(after) and after[j] == line:
                    pairs.append((i, j, False))
                    j += 1
                elif line.lstrip().startswith("A64_MARK(("):
                    pairs.append((i, None, True))
                else:
                    pairs.append((i, j, False))
                    j += 1
            decided = [(i, j, gone) for i, j, gone in pairs if gone or after[j] != before[i]]
            for run_seed in range(6):
                try:
                    seen = execute(before, seed * 100 + run_seed)
                except Run:
                    continue
                for i, j, gone in decided:
                    for a, n, sp in seen.get(i, ()):
                        self.assertTrue(sp <= a and a + n <= 0x7000_0000_0000, (seed, run_seed, before[i], hex(a), n, hex(sp)))
            total += sum(1 for l in before if "recomp_st" in l and "_sp(" not in l or l.lstrip().startswith("A64_MARK(("))
            dropped += len(decided)
        self.assertGreater(dropped, 300, (dropped, total))


if __name__ == "__main__":
    unittest.main()
