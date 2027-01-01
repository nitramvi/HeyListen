# Copyright (C) 2026 Sacrappy

"""Writes the body of a native unit for hl/physics/Machine.h from the guest function's instructions.

The output is a sequence of calls on a `Machine m` (one statement per guest instruction, labels at the branch targets), meant to be
#included in a function that defines `L_end` (the guest returned) and `L_dec` (the call is declined). It names the guest's
registers and offsets, so it lives in the bridge (engine/native/src/bridge), not in a module.

    python -I tools/native/gen_native_body.py --listing 81779980.s --start 0x81779980 --end 0x8177afa4 > ContactJacBody.inc
    python -I tools/native/gen_native_body.py --disasm 0x81779980 0x8177afa4 > 81779980.s     (reads the game's executable
        image from OOT_EXEFS, local only)

The listing has one instruction a line: `<hex address>: <mnemonic> <operands>` (capstone's text).
"""
import argparse
import re
import sys

BCOND = {"eq": 0, "ne": 1, "hs": 2, "cs": 2, "lo": 3, "cc": 3, "mi": 4, "pl": 5, "vs": 6, "vc": 7, "hi": 8, "ls": 9, "ge": 10,
         "lt": 11, "gt": 12, "le": 13}


def split_ops(s):
    out, depth, cur = [], 0, ""
    for ch in s:
        if ch in "[{":
            depth += 1
        elif ch in "]}":
            depth -= 1
        if ch == "," and depth == 0:
            out.append(cur.strip())
            cur = ""
        else:
            cur += ch
    if cur.strip():
        out.append(cur.strip())
    return out


def imm(s):
    s = s.strip().lstrip("#")
    return int(s, 0)


class Gen:
    def __init__(self, insns, start, end):
        self.insns = insns
        self.start, self.end = start, end
        self.targets = set()
        for a, m, o in insns:
            for t in self.branch_targets(m, o):
                self.targets.add(t)
        self.out = []

    def branch_targets(self, m, o):
        ops = split_ops(o)
        if m == "b" or m.startswith("b.") or m in ("cbz", "cbnz", "tbz", "tbnz"):
            return [imm(ops[-1])]
        return []

    # ---- registers ----
    @staticmethod
    def is_x(r):
        return r == "sp" or r == "xzr" or re.fullmatch(r"x\d+", r) is not None

    @staticmethod
    def is_w(r):
        return r == "wzr" or re.fullmatch(r"w\d+", r) is not None

    def rd(self, r):
        if r in ("xzr", "wzr"):
            return "0ull"
        if r == "sp":
            return "m.x[31]"
        n = int(r[1:])
        return "m.x[%d]" % n if r[0] == "x" else "(uint32_t)m.x[%d]" % n

    def wr(self, r, e):
        if r in ("xzr", "wzr"):
            return "(void)(%s);" % e
        if r == "sp":
            return "m.x[31] = (%s);" % e
        n = int(r[1:])
        return "m.x[%d] = %s(%s);" % (n, "" if r[0] == "x" else "(uint32_t)", e)

    def val(self, o):   # a register or immediate operand as a value
        o = o.strip()
        if o.startswith("#"):
            return "%dll" % imm(o) if imm(o) < 0 else "%#xull" % imm(o)
        return self.rd(o)

    @staticmethod
    def vreg(s):   # 'v24.4s' / 'q3' / 'd4' / 's5' -> (number, arrangement)
        mm = re.fullmatch(r"([vqdsb])(\d+)(?:\.(\w+))?(?:\[(\d+)\])?", s.strip())
        if not mm:
            raise ValueError("vreg " + s)
        return int(mm.group(2)), mm.group(3), (int(mm.group(4)) if mm.group(4) is not None else None), mm.group(1)

    # ---- memory operands ----
    def mem(self, o, tail):
        """-> (address expression, pre statement, post statement). o is '[x3, #0x40]' (+ optional '!'), tail the post-index."""
        pre = post = ""
        o = o.strip()
        wb = o.endswith("!")
        o = o.rstrip("!")
        inner = o[1:-1]
        parts = [p.strip() for p in inner.split(",")]
        base = parts[0]
        off = "0"
        if len(parts) > 1:
            if parts[1].startswith("#"):
                off = "(uint64_t)%dll" % imm(parts[1])
            else:
                off = self.rd(parts[1])
                if len(parts) > 2:
                    sh = re.fullmatch(r"lsl #(\d+)", parts[2]).group(1)
                    off = "(%s << %s)" % (off, sh)
        b = self.rd(base)
        if wb:
            pre = "m.x[%s] = %s + %s;" % ("31" if base == "sp" else base[1:], b, off)
            return b, pre, post, True
        if tail is not None:
            post = "m.x[%s] += (uint64_t)%dll;" % ("31" if base == "sp" else base[1:], imm(tail))
            return b, pre, post, False
        return "(%s + %s)" % (b, off), pre, post, False

    def addr(self, o, tail):
        a, pre, post, wb = self.mem(o, tail)
        if wb:   # pre-index: the base is updated first
            return a, pre, post
        return a, pre, post

    # ---- one instruction ----
    def emit(self, a, m, o):
        ops = split_ops(o)
        v = self.vreg
        W = lambda s: "/*%x*/ %s" % (a, s)
        T = lambda x: "L_%x" % x

        def mem_stmt(width_tail, body):
            pass

        if m in ("pacibsp", "nop"):
            return ""
        if m in ("retab", "ret"):
            return "goto L_end;"
        if m in ("bl", "blr", "br"):
            return "{ m.callout(%#xull); goto L_dec; }" % a
        if m == "b":
            t = imm(ops[0])
            if t <= a:
                return "{ m.back(); if (m.why != Why::none) goto L_dec; goto %s; }" % T(t)
            return "goto %s;" % T(t)
        if m.startswith("b."):
            t = imm(ops[0])
            c = BCOND[m[2:]]
            if t <= a:
                return "if (m.cond(%d)) { m.back(); if (m.why != Why::none) goto L_dec; goto %s; }" % (c, T(t))
            return "if (m.cond(%d)) goto %s;" % (c, T(t))
        if m in ("cbz", "cbnz", "tbz", "tbnz"):
            t = imm(ops[-1])
            if m in ("cbz", "cbnz"):
                c = "%s %s 0" % (self.rd(ops[0]), "==" if m == "cbz" else "!=")
            else:
                c = "((%s >> %d) & 1) %s 0" % (self.rd(ops[0]), imm(ops[1]), "==" if m == "tbz" else "!=")
            if t <= a:
                return "if (%s) { m.back(); if (m.why != Why::none) goto L_dec; goto %s; }" % (c, T(t))
            return "if (%s) goto %s;" % (c, T(t))

        # ---- loads and stores ----
        if m in ("ldr", "ldur", "ldrb", "ldrh", "ldrsw", "str", "strb", "strh", "stur", "ldp", "stp"):
            tail = ops[-1] if (len(ops) > (3 if m in ("ldp", "stp") else 2) and not ops[-1].startswith("[")) else None
            memop = [x for x in ops if x.startswith("[")][0]
            ad, pre, post, wb = self.mem(memop, tail)
            if m in ("ldp", "stp"):
                r1, r2 = ops[0], ops[1]
                k = r1[0]
                sz = {"x": 8, "w": 4, "s": 4, "d": 8, "q": 16}[k]
                s = ["{"]
                if pre:
                    s.append(pre)
                s.append("const uint64_t ea = %s;" % (ad if not wb else ad.replace("m.x", "m.x")))
                if wb:
                    s[-1] = "const uint64_t ea = %s;" % self.rd(memop.strip("[]!").split(",")[0].strip())
                for i, r in enumerate((r1, r2)):
                    e = "ea + %d" % (i * sz)
                    if m == "ldp":
                        s.append(self.load_reg(r, e, sz))
                    else:
                        s.append(self.store_reg(r, e, sz))
                if post:
                    s.append(post)
                s.append("}")
                return " ".join(s)
            r = ops[0]
            k = r[0]
            if m in ("ldrb", "strb"):
                sz = 1
            elif m in ("ldrh", "strh"):
                sz = 2
            elif m == "ldrsw":
                sz = 4
            else:
                sz = {"x": 8, "w": 4, "s": 4, "d": 8, "q": 16}[k]
            s = ["{"]
            if pre:
                s.append(pre)
            if wb:
                s.append("const uint64_t ea = %s;" % self.rd(memop.strip("[]!").split(",")[0].strip()))
            else:
                s.append("const uint64_t ea = %s;" % ad)
            if m.startswith("ld"):
                s.append(self.load_reg(r, "ea", sz, signed=(m == "ldrsw")))
            else:
                s.append(self.store_reg(r, "ea", sz))
            if post:
                s.append(post)
            s.append("}")
            return " ".join(s)
        if m == "ld1r":
            mm = re.fullmatch(r"\{v(\d+)\.(\w+)\}", ops[0])
            n, arr = int(mm.group(1)), mm.group(2)
            ad, pre, post, wb = self.mem(ops[1], ops[2] if len(ops) > 2 else None)
            if arr == "2s":
                return "m.v[%d] = Machine::lo64(Machine::bc<0>(m.ld32v(%s)));" % (n, ad)
            return "m.v[%d] = _mm_castsi128_ps(_mm_set1_epi64x((long long)m.ld64(%s)));" % (n, ad)
        if m == "st1":
            mm = re.fullmatch(r"\{v(\d+)\.h\}\[(\d)\]", ops[0])
            ad, pre, post, wb = self.mem(ops[1], None)
            return "m.st16lane<%d>(%s, m.v[%s]);" % (int(mm.group(2)), ad, mm.group(1))

        # ---- integer ----
        if m == "mov" and (self.is_x(ops[0]) or self.is_w(ops[0])):
            return self.wr(ops[0], self.val(ops[1]))
        if m == "movk":
            sh = imm(ops[2].split("lsl")[1]) if len(ops) > 2 else 0
            r = ops[0]
            mask = (0xffff << sh)
            return self.wr(r, "(%s & ~%#xull) | ((uint64_t)%#x << %d)" % (self.rd(r), mask, imm(ops[1]), sh))
        if m in ("adrp", "adr"):
            return self.wr(ops[0], "%#xull" % imm(ops[1]))
        if m in ("add", "sub", "subs", "adds") and not ops[0].startswith("v"):
            rhs = self.val(ops[2])
            if len(ops) > 3:
                rhs = "(%s << %d)" % (rhs, imm(ops[3].split("lsl")[1]))
            op = "+" if m.startswith("add") else "-"
            wide = "m.flags_sub(%s, %s, %s);" % (self.rd(ops[1]), rhs, "true" if self.is_w(ops[0]) else "false")
            s = self.wr(ops[0], "%s %s %s" % (self.rd(ops[1]), op, rhs))
            if m == "subs":
                return "{ " + wide + " " + s + " }"
            return s
        if m == "cmp":
            return "m.flags_sub(%s, %s, %s);" % (self.rd(ops[0]), self.val(ops[1]), "true" if self.is_w(ops[0]) else "false")
        if m == "neg":
            return self.wr(ops[0], "0ull - %s" % self.rd(ops[1]))
        if m in ("and", "orr", "eor", "tst", "bic") and not ops[0].startswith("v") and (self.is_x(ops[0]) or self.is_w(ops[0])):
            if m == "tst":
                rhs = self.val(ops[1])
                w = "true" if self.is_w(ops[0]) else "false"
                return "m.flags_logic(%s & %s, %s);" % (self.rd(ops[0]), rhs, w)
            rhs = self.val(ops[2])
            if len(ops) > 3:
                rhs = "(%s << %d)" % (rhs, imm(ops[3].split("lsl")[1]))
            op = {"and": "&", "orr": "|", "eor": "^"}[m]
            return self.wr(ops[0], "%s %s %s" % (self.rd(ops[1]), op, rhs))
        if m == "tst":
            return "m.flags_logic(%s & %s, %s);" % (self.rd(ops[0]), self.val(ops[1]), "true" if self.is_w(ops[0]) else "false")
        if m == "lsr":
            return self.wr(ops[0], "%s >> %d" % (self.rd(ops[1]), imm(ops[2])))
        if m in ("bfi", "bfxil"):
            lsb, wd = imm(ops[2]), imm(ops[3])
            mask = (1 << wd) - 1
            if m == "bfi":
                return self.wr(ops[0], "(%s & ~((uint64_t)%#x << %d)) | ((%s & %#x) << %d)" % (self.rd(ops[0]), mask, lsb, self.rd(ops[1]), mask, lsb))
            return self.wr(ops[0], "(%s & ~(uint64_t)%#x) | ((%s >> %d) & %#x)" % (self.rd(ops[0]), mask, self.rd(ops[1]), lsb, mask))
        if m == "csel":
            return self.wr(ops[0], "m.cond(%d) ? %s : %s" % (BCOND[ops[3]], self.rd(ops[1]), self.rd(ops[2])))
        if m == "cset":
            return self.wr(ops[0], "m.cond(%d) ? 1 : 0" % BCOND[ops[1]])

        # ---- floating point and vectors ----
        def reg(o):
            return v(o)[0]

        def arr(o):
            return v(o)[1]

        def el(o):
            return v(o)[2]

        def V(o):
            return "m.v[%d]" % reg(o)

        def setv(o, e):
            return "m.v[%d] = %s;" % (reg(o), e)

        if m == "mov":   # vector forms
            d, s_ = ops
            if re.fullmatch(r"v\d+\.16b", d) and re.fullmatch(r"v\d+\.16b", s_):
                return setv(d, V(s_))
            if re.fullmatch(r"v\d+\.s\[\d\]", d):
                if self.is_w(s_):
                    return setv(d, "Machine::ins_w<%d>(%s, %s)" % (el(d), V(d), self.rd(s_)))
                return setv(d, "Machine::ins_s<%d, %d>(%s, %s)" % (el(d), el(s_), V(d), V(s_)))
            if re.fullmatch(r"v\d+\.d\[\d\]", d):
                return setv(d, "Machine::ins_d<%d, %d>(%s, %s)" % (el(d), el(s_), V(d), V(s_)))
            if re.fullmatch(r"s\d+", d):
                return setv(d, "Machine::from32(Machine::lane_bits<%d>(%s))" % (el(s_), V(s_)))
            raise ValueError("mov " + o)
        if m == "movi":
            d = ops[0]
            if len(ops) == 2 and imm(ops[1]) == 0:
                return setv(d, "Machine::zero()")
            if len(ops) == 3:
                return setv(d, "_mm_castsi128_ps(_mm_set1_epi32((int)(%#xu << %d)))" % (imm(ops[1]), imm(ops[2].split("lsl")[1])))
            raise ValueError("movi " + o)
        if m == "dup":
            d, s_ = ops
            if self.is_w(s_):
                return setv(d, "_mm_castsi128_ps(_mm_set1_epi32((int)%s))" % self.rd(s_))
            e = "Machine::bc<%d>(%s)" % (el(s_), V(s_))
            return setv(d, "Machine::lo64(%s)" % e if arr(d) == "2s" else e)
        if m == "ext":
            d, n_, m_, k = ops
            if arr(d) == "16b":
                return setv(d, "Machine::ext<%d>(%s, %s)" % (imm(k), V(n_), V(m_)))
            return setv(d, "Machine::ext8b<%d>(%s, %s)" % (imm(k), V(n_), V(m_)))
        if m in ("zip1", "zip2"):
            assert arr(ops[0]) == "2s"
            return setv(ops[0], "Machine::%s_2s(%s, %s)" % (m, V(ops[1]), V(ops[2])))
        if m == "tbl":
            tab = re.fullmatch(r"\{(v\d+\.16b)\}", ops[1]).group(1)
            return setv(ops[0], "Machine::tbl1(%s, %s)" % (V(tab), V(ops[2])))
        if m in ("and", "orr", "bic", "orn", "bsl", "bit", "bif"):
            f = {"and": "andv", "orr": "orv", "bic": "bicv", "orn": "ornv"}.get(m, m)
            e = "Machine::%s(%s, %s%s)" % (f, V(ops[0]) if m in ("bsl", "bit", "bif") else V(ops[1]),
                                           V(ops[1]) if m in ("bsl", "bit", "bif") else V(ops[2]), (", " + V(ops[2])) if m in ("bsl", "bit", "bif") else "")
            return setv(ops[0], "Machine::lo64(%s)" % e if arr(ops[0]) == "8b" else e)
        if m == "mvn":
            return setv(ops[0], "Machine::notv(%s)" % V(ops[1]))
        if m == "cmeq":
            b = "Machine::zero()" if ops[2].startswith("#") else V(ops[2])
            return setv(ops[0], "Machine::cmeq4(%s, %s)" % (V(ops[1]), b))
        if m == "add":   # vector integer add
            return setv(ops[0], "Machine::add4i(%s, %s)" % (V(ops[1]), V(ops[2])))
        if m == "shrn":
            return setv(ops[0], "Machine::shrn4h<%d>(%s)" % (imm(ops[2]), V(ops[1])))
        if m == "ssra":
            return setv(ops[0], "Machine::ssra2s<%d>(%s, %s)" % (imm(ops[2]), V(ops[0]), V(ops[1])))
        if m in ("fadd", "fsub", "fmul"):
            d, n_, m_ = ops
            a = arr(d)
            by_el = el(m_) is not None
            rhs = "Machine::bc<%d>(%s)" % (el(m_), V(m_)) if by_el else V(m_)
            if a == "4s":
                return setv(d, "m.%s4(%s, %s)" % (m, V(n_), rhs))
            if a == "2s":
                return setv(d, "m.%s2(%s, %s)" % (m, V(n_), rhs))
            if d[0] == "s":
                return setv(d, "m.%ss(%s, %s)" % (m, V(n_), V(m_)))
            if d[0] == "d":
                return setv(d, "m.%s_d(%s, %s)" % (m, V(n_), V(m_)))
        if m == "faddp":
            return setv(ops[0], "m.faddp2(%s, %s)" % (V(ops[1]), V(ops[2])))
        if m == "fdiv":
            d, n_, m_ = ops
            return setv(d, "m.fdiv4(%s, %s)" % (V(n_), V(m_)) if arr(d) == "4s" else "m.fdivs(%s, %s)" % (V(n_), V(m_)))
        if m == "fsqrt":
            return setv(ops[0], "m.fsqrt4(%s)" % V(ops[1]))
        if m in ("fmin", "fmax"):
            return setv(ops[0], "m.%s4(%s, %s)" % (m, V(ops[1]), V(ops[2])))
        if m == "fneg":
            d = ops[0]
            a = arr(d)
            f = "neg4" if a == "4s" else "neg2" if a == "2s" else "negs" if d[0] == "s" else "negd"
            return setv(d, "Machine::%s(%s)" % (f, V(ops[1])))
        if m == "fcvt":
            d, s_ = ops
            return setv(d, "m.fcvt_ds(%s)" % V(s_) if d[0] == "d" else "m.fcvt_sd(%s)" % V(s_))
        if m == "fcvtzs":
            return setv(ops[0], "m.fcvtzs4(%s)" % V(ops[1]))
        if m == "scvtf":
            return setv(ops[0], "m.scvtfs(%s)" % self.rd(ops[1]))
        if m == "fcmp":
            d = ops[0][0]
            if d == "s":
                b = "0.0f" if ops[1].startswith("#") else "Machine::lf(%s)" % V(ops[1])
                return "m.fcmp_f(Machine::lf(%s), %s); if (!m.ok()) goto L_dec;" % (V(ops[0]), b)
            b = "0.0" if ops[1].startswith("#") else "Machine::ldb(%s)" % V(ops[1])
            return "m.fcmp_d(Machine::ldb(%s), %s); if (!m.ok()) goto L_dec;" % (V(ops[0]), b)
        if m == "fcsel":
            return setv(ops[0], "m.cond(%d) ? Machine::lo64(%s) : Machine::lo64(%s)" % (BCOND[ops[3]], V(ops[1]), V(ops[2])))
        if m == "fmov":
            d, s_ = ops
            if s_.startswith("#"):
                return setv(d, "Machine::s1(%s)" % ("1.0f" if abs(float(s_[1:]) - 1.0) < 1e-9 else float(s_[1:])))
            if self.is_x(d) or self.is_w(d):
                return self.wr(d, "Machine::dbits(%s)" % V(s_) if d[0] == "x" else "Machine::lbits(%s)" % V(s_))
            if self.is_x(s_) or self.is_w(s_):
                return setv(d, "Machine::from64(%s)" % self.rd(s_) if d[0] == "d" else "Machine::from32((uint32_t)%s)" % self.rd(s_))
            return setv(d, "Machine::lo64(%s)" % V(s_))
        if m in ("fcmgt", "fcmge", "fcmeq"):
            d = ops[0]
            if m == "fcmeq":
                return setv(d, "m.fcmeqz4(%s)" % V(ops[1]))
            f = "fcmgt4" if (m == "fcmgt" and arr(d) == "4s") else "fcmgt2" if m == "fcmgt" else "fcmge4"
            return setv(d, "m.%s(%s, %s)" % (f, V(ops[1]), V(ops[2])))
        raise ValueError("unhandled: %s %s" % (m, o))

    def load_reg(self, r, ea, sz, signed=False):
        k = r[0]
        if k in "xw":
            e = {1: "m.ld8", 2: "m.ld16", 4: "m.ld32", 8: "m.ld64"}[sz]
            if signed:
                return self.wr(r, "m.ldsw(%s)" % ea)
            return self.wr(r, "%s(%s)" % (e, ea))
        n = int(r[1:])
        e = {"s": "Machine::from32((uint32_t)m.ld32(%s))", "d": "m.ld64v(%s)", "q": "m.ld128(%s)"}[k] % ea
        return "m.v[%d] = %s;" % (n, e)

    def store_reg(self, r, ea, sz):
        k = r[0]
        if k in "xw":
            e = {1: "m.st8", 2: "m.st16", 4: "m.st32", 8: "m.st64"}[sz]
            return "%s(%s, %s);" % (e, ea, self.rd(r))
        n = int(r[1:])
        e = {"s": "m.st32v", "d": "m.st64v", "q": "m.st128"}[k]
        return "%s(%s, m.v[%d]);" % (e, ea, n)

    def run(self):
        for a, m, o in self.insns:
            if a in self.targets:
                self.out.append("L_%x:;" % a)
            try:
                s = self.emit(a, m, o)
            except Exception as e:   # report with the instruction
                raise SystemExit("%x: %s %s: %s" % (a, m, o, e))
            if s:
                self.out.append("    /*%x*/ %s" % (a, s))
        return "\n".join(self.out)


def read_listing(path, start, end):
    ins = []
    for line in open(path, encoding="utf-8", errors="replace"):
        mm = re.match(r"([0-9a-f]+): (\S+)\s*(.*)$", line.strip())
        if not mm:
            continue
        a = int(mm.group(1), 16)
        if a < start or a >= end:
            continue
        ins.append((a, mm.group(2), mm.group(3)))
    return ins


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--listing")
    ap.add_argument("--start", type=lambda s: int(s, 0))
    ap.add_argument("--end", type=lambda s: int(s, 0))
    a = ap.parse_args()
    ins = read_listing(a.listing, a.start, a.end)
    g = Gen(ins, a.start, a.end)
    sys.stdout.write("// Generated by tools/native/gen_native_body.py from the guest function's instructions. Not edited by hand.\n")
    sys.stdout.write(g.run() + "\n")


if __name__ == "__main__":
    main()
