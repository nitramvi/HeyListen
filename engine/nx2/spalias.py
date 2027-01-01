# Copyright (C) 2026 Sacrappy
"""(SPALIAS1) Stores through a register that holds SP plus something provably inside the function's own frame leave out their page marks
(A64_SP_ALIAS).

Why. The kit's stack_stores / frame_stores, nx2/stackmarks.py and nx2/markalias.py see a store only when its base is SP itself, x29 as the
frame pointer, or SP plus a constant inside one straight-line run (no label, branch or call between the `add x9, sp, #K` and the store).
A frame-local array written in a loop is none of these: 0x8009bb80 initialises 11 view records of 168 bytes at `add x9, sp, #392` with
`add x12, x9, x8` (x8 counting from -1848 up to 0 by 168), and every one of the ~35 stores of an iteration kept its mark (a group mark of
the kit, a `movb $1,(a64_dirty)` pair, per iteration: RESCUE9 measured 12 % of that function's samples).

What. A forward dataflow over the function's own control flow (the labels and gotos of the lifted C), on the registers x0-x30 and SP:
each holds nothing known, or an integer (a strided interval: lo, lo+step, ..., hi), or the entry value of SP plus such an interval. The
transfer functions are exact for ADD / SUB immediate and register (shifted), MOV, constant loads, the 32-bit mask, and the write-back
of pre/post-indexed accesses; every other write to a register makes it unknown, a guest call (f_xxxx, A64_ICALL) makes x0-x18 and x30
unknown (x19-x29 and SP are what the callee keeps: the ABI the guest itself relies on), a helper the pass does not know (hos_*, a gate,
a trap) makes everything unknown, a write to SP other than ADD / SUB of a constant makes SP unknown (then no store is dropped at all).
At a join the intervals widen to their hull (and their common stride); a counted loop is followed iteration by iteration (the flag Z a
`subs` / `adds` / `cmp` sets is tied to its register, so the branch on it refines the register: `x8 != 0` on the edge that loops), up to
A64_SP_ALIAS_JOINS joins of a block (default 64), after which the registers that still change become unknown.
A store (or the group mark of the kit's grouping, A64_MARK(base + lo, n)) is dropped only where the whole byte range it can reach,
[value.lo + offset, value.hi + offset + size), lies in [SP, entry SP): the frame of this call, at or above the current SP and below the
SP the function was entered with. Everything the dataflow cannot prove keeps its mark.

Why it is exact. A mark is a hint for the GPU side: the renderer collects the marks of the pages the GPU can read (the GPU mappings and
the native pools: nvdrv.c hos_gpu_guest_ranges_exact, rx_backend.c collect_in) and of no other page, and a64_dirty has no other reader
(hos_coldwatch only clears regions it already watches). The guest stack of a thread is never in such a page: that is the premise of the
kit's own _sp stores, of stackmarks.py and of markalias.py's SP roots, and HL_STACK_WATCH_CHECK=1 checks it (nvdrv.c). A store the proof
puts inside [SP, entry SP) writes the stack frame of this very call, the memory those stores through SP itself have always had no mark
for, so omitting its mark changes nothing the premise lets anyone read; the data written is not touched. The bound is proven, not
assumed: an unbounded index, a join with a value the proof lost, a call that clobbered the register, a write to SP the proof does not
follow, all keep the mark.

Not touched: a function whose registers are C locals (xN_), the functions the gates and hooks name (their lifted text is hashed;
markalias.protected()), a function with a label or a goto inside a multi-line block, stores in a line with a loop, and every store the
kit's address forms do not parse. A64_SP_ALIAS=0 turns the pass off (unset or 1: on); A64_MARK_STACK=1 / A64_MARK_FRAME=1 (the kit's
switches: marks kept on stack stores) turn it off too. Running it again changes nothing.
"""
import math
import os
import re
from collections import deque

import a64_lift

MG_STORE = a64_lift.MG_STORE
MG_CALL = a64_lift.MG_CALL
MG_PLAIN = a64_lift.MG_PLAIN
REG_WRITE = a64_lift.REG_WRITE
MG_HEAD = a64_lift.MG_HEAD
MG_OWN_MARK = a64_lift.MG_OWN_MARK
MARK_LINE = re.compile(r"\s*A64_MARK\(\(c->x\[(\d+)\] \+ \(uint64_t\)\(int64_t\)\((-?\d+)\)\), (\d+)\);\Z")

IF = re.compile(r"\bif\b|\?")
LABEL = re.compile(r"\s*(L_[0-9a-f]+):")
GOTO = re.compile(r"\bgoto (L_[0-9a-f]+);")
HEAD_DEF = re.compile(r"void (f_[0-9a-f]+)\([^;]*\{\s*\Z")
Z = r"(?:fz_|c->z)"
ZWRITE = re.compile(r"(?<![\w>.])" + Z + r"\s*=(?!=)|\bc->z\s*=(?!=)")
# one instruction of the lift's text (the same shapes nx2/markalias.py reads, with the flag block the S forms add)
TAIL = r"(?: \{ uint64_t _fa=[^{}]*\})? \}\Z"
ADDI = re.compile(r"\{ uint64_t _a=c->x\[(\d+)\], _b=(\d+)ULL; uint64_t _r=_a([+-])_b; c->x\[(\d+)\]=_r;" + TAIL)
ADDR = re.compile(r"\{ uint64_t _a=c->x\[(\d+)\],_b=\(\(c->x\[(\d+)\]\) << (\d+)\),_r=_a([+-])_b; c->x\[(\d+)\]=_r;" + TAIL)
CMPI = re.compile(r"\{ uint64_t _a=c->x\[(\d+)\], _b=(\d+)ULL; uint64_t _r=_a-_b; \{ uint64_t _fa=[^{}]*\} \}\Z")
MOVR = re.compile(r"\{ uint64_t _r = \(\(uint64_t\)0 \| \(\(c->x\[(\d+)\]\) << 0\)\); c->x\[(\d+)\] = _r; \}\Z")
CONST = re.compile(r"c->x\[(\d+)\] = 0x([0-9a-f]+)ULL;\Z")
MASK32 = re.compile(r"c->x\[(\d+)\] &= 0xFFFFFFFFULL;\Z")
ZFLAG = re.compile(r"(?<![\w>.])" + Z + r"=\(_fr==0\);")
BDEF = re.compile(r"uint64_t _b=c->x\[(\d+)\]; int64_t _o=(-?\d+);")
WBACK = re.compile(r"c->x\[(\d+)\]=_b\+_o;")
# branches on the flag Z or on a register, as the lift writes them
BR_Z = re.compile(r"if ?\((!?)" + Z + r"\) \{ goto (L_[0-9a-f]+); \}\Z")
BR_R = re.compile(r"if ?\(c->x\[(\d+)\] (!=|==) 0\) \{ goto (L_[0-9a-f]+); \}\Z")
# helpers that compute on values and leave the general registers alone (a pointer to one is `&c->x[N]`, which the write test sees)
TRANSPARENT = re.compile(r"(?:A64_POLL|A64_MARK|A64_PTR|A64_BK_PROBE|A64_NAT_\w+|RECOMP_\w+|a64_bk_\w+|a64_nat_\w+|a64_fcmp\w*|a64_v\w+|a64_fpx\w*|"
                         r"a64_ext\w*|_mm_\w+|__builtin_\w+|__atomic_\w+|recomp_barrier|switch|case|else|return|__attribute__)\Z")
CALL = re.compile(r"(?:f_[0-9a-f]+|A64_ICALL)\Z")
ENDS = re.compile(r"(?:TAILCALL|A64_IJUMP)\Z")

LIM = 1 << 40
MAXN = 1 << 15
CALLER_SAVED = tuple(range(0, 19)) + (30,)
_tok = {}


def on():
    v = os.environ.get("A64_SP_ALIAS", "1").strip().lower()
    if v in ("", "1", "on", "true", "yes"):
        return not (os.environ.get("A64_MARK_STACK") or os.environ.get("A64_MARK_FRAME"))
    if v in ("0", "off", "false", "no"):
        return False
    raise SystemExit("A64_SP_ALIAS=%s: 1 or 0" % os.environ.get("A64_SP_ALIAS"))


def max_joins():
    try:
        return max(2, int(os.environ.get("A64_SP_ALIAS_JOINS", "64")))
    except ValueError:
        return 64


# ---- values: None (unknown) or (kind, lo, hi, step): kind "i" integers, "p" entry SP + integers; lo, lo+step, ..., hi (step 0: one value)

def norm(kind, lo, hi, s):
    if lo > hi or lo < -LIM or hi > LIM:
        return None
    if lo == hi:
        return (kind, lo, hi, 0)
    if s <= 0:
        s = 1
    if (hi - lo) % s:
        hi -= (hi - lo) % s
    if (hi - lo) // s >= MAXN:
        return None
    return (kind, lo, hi, s)


def vjoin(a, b):
    if a == b:
        return a
    if a is None or b is None or a[0] != b[0]:
        return None
    return norm(a[0], min(a[1], b[1]), max(a[2], b[2]), math.gcd(math.gcd(a[3], b[3]), abs(a[1] - b[1])))


def vadd(a, b, sub=False):
    if a is None or b is None:
        return None
    if sub:
        if b[0] == "p":
            return norm("i", a[1] - b[2], a[2] - b[1], math.gcd(a[3], b[3])) if a[0] == "p" else None
        if a[0] == "i" and b[0] == "i":
            return norm("i", a[1] - b[2], a[2] - b[1], math.gcd(a[3], b[3]))
        return norm("p", a[1] - b[2], a[2] - b[1], math.gcd(a[3], b[3]))
    if a[0] == "p" and b[0] == "p":
        return None
    return norm("p" if "p" in (a[0], b[0]) else "i", a[1] + b[1], a[2] + b[2], math.gcd(a[3], b[3]))


def const(v):
    v &= (1 << 64) - 1
    if v >= 1 << 63:
        v -= 1 << 64
    return norm("i", v, v, 0)


def vshift(a, sh):
    if a is None or a[0] != "i" or sh > 20:
        return None
    return norm("i", a[1] << sh, a[2] << sh, a[3] << sh)


def vmask32(a):
    if a is None or a[0] != "i":
        return None
    if a[1] == a[2]:
        return const(a[1] & 0xFFFFFFFF)
    return a if 0 <= a[1] and a[2] <= 0xFFFFFFFF else None


def has(a, k):
    return a[1] <= k <= a[2] and (a[3] == 0 or (k - a[1]) % a[3] == 0)


def vrefine(a, k, equal):
    """a restricted to the values equal (or not equal) to k; False when none is left"""
    if a is None or a[0] != "i":
        return a
    if equal:
        return const(k) if has(a, k) else False
    if not has(a, k):
        return a
    if a[1] == a[2]:
        return False
    if a[1] == k:
        return norm("i", a[1] + a[3], a[2], a[3])
    if a[2] == k:
        return norm("i", a[1], a[2] - a[3], a[3])
    return a


# ---- one line, read once

def _zmode(s):
    """what the instruction does to Z: "eq0" (Z = result == 0), "other" (written some other way), "none" """
    if ZFLAG.search(s):
        return "eq0"
    return "other" if ZWRITE.search(s) else "none"


def line_op(line):
    """what the line does to the registers, as a tuple: ("nop",), ("add", D, B, k, sub, zmode), ("addr", D, B, M, sh, sub, zmode), ("cmp", R, k),
    ("mov", D, S), ("const", D, v), ("mask", D), ("gen", writes, wb, kill_all, call, zw)"""
    s = line.strip()
    m = LABEL.match(s)
    if m:
        s = s[m.end():].lstrip("; ").strip()
    if not s or s.startswith("/*"):
        return ("nop",)
    if "c->x" not in s and "(" not in s and "fz_" not in s and "c->z" not in s:
        return ("nop",)
    m = ADDI.match(s)
    if m:
        zm = _zmode(s)
        if not (m.group(4) == "31" and zm != "none"):
            return ("add", int(m.group(4)), int(m.group(1)), int(m.group(2)), m.group(3) == "-", zm)
    m = ADDR.match(s)
    if m and "31" not in (m.group(1), m.group(2), m.group(5)):
        return ("addr", int(m.group(5)), int(m.group(1)), int(m.group(2)), int(m.group(3)), m.group(4) == "-", _zmode(s))
    m = CMPI.match(s)
    if m and ZFLAG.search(s):
        return ("cmp", int(m.group(1)), int(m.group(2)))
    m = MOVR.match(s)
    if m:
        return ("mov", int(m.group(2)), int(m.group(1)))
    m = CONST.match(s)
    if m:
        return ("const", int(m.group(1)), int(m.group(2), 16))
    m = MASK32.match(s)
    if m:
        return ("mask", int(m.group(1)))
    writes = {int(a or b) for a, b in REG_WRITE.findall(s)} if ("=" in s or "&c->x" in s or "++" in s or "--" in s) else set()
    kill_all = "c->x" in s and re.search(r"c->x(?![\[\w])", s) is not None
    call = False
    if "(" in s:
        for t in MG_CALL.findall(s):
            r = _tok.get(t)
            if r is None:
                if MG_PLAIN.match(t) or TRANSPARENT.match(t):
                    r = 0
                elif CALL.match(t):
                    r = 1
                elif ENDS.match(t):
                    r = 2
                else:
                    r = 3
                _tok[t] = r
            if r == 1:
                call = True
            elif r == 3:
                kill_all = True
    wb = None
    if "_o" in s and WBACK.search(s):
        d = BDEF.findall(s)
        w = WBACK.findall(s)
        if len(d) == 1 and len(w) == 1 and s.count("uint64_t _b=") == 1:
            wb = (int(w[0]), int(d[0][0]), int(d[0][1]))
            writes.discard(wb[0])
    return ("gen", frozenset(writes), wb, kill_all, call, bool(ZWRITE.search(s)))


# ---- states: (registers tuple of 32 values, flag relation: None or (register, k) meaning Z == (register == k))

def sjoin(a, b):
    if a is b:
        return a
    ra = a[0]
    rb = b[0]
    regs = tuple(x if x == y else vjoin(x, y) for x, y in zip(ra, rb))
    return (regs, a[1] if a[1] == b[1] else None)


def step(st, op):
    tag = op[0]
    if tag == "nop":
        return st
    regs, fl = st
    if tag == "gen":
        _, writes, wb, kill_all, call, zw = op
        if kill_all:
            return ((None,) * 32, None)
        if not writes and wb is None and not call and not zw:
            return st
        r = list(regs)
        if wb is not None:
            r[wb[0]] = vadd(regs[wb[1]], const(wb[2]))
        for w in writes:
            r[w] = None
        if call:
            for w in CALLER_SAVED:
                r[w] = None
            fl = None
        elif zw:
            fl = None
        elif fl is not None and (fl[0] in writes or (wb is not None and fl[0] == wb[0])):
            fl = None
        return (tuple(r), fl)
    r = list(regs)
    if tag == "cmp":
        return (regs, (op[1], op[2]))
    if tag == "add":
        _, d, b, k, sub, zm = op
        r[d] = vadd(regs[b], const(k), sub)
    elif tag == "addr":
        _, d, a, m, sh, sub, zm = op
        r[d] = vadd(regs[a], vshift(regs[m], sh), sub)
    else:
        zm = "none"
        d = op[1]
        if tag == "mov":
            r[d] = regs[op[2]] if op[2] != 31 else None
        elif tag == "const":
            r[d] = const(op[2]) if d != 31 else None
        elif tag == "mask":
            r[d] = vmask32(regs[d])
    if zm == "eq0":
        fl = (d, 0)
    elif zm == "other" or (fl is not None and fl[0] == d):
        fl = None
    return (tuple(r), fl)


def refine(st, zval):
    """the state on the edge where Z == zval (a flag relation known), or False when the edge cannot be taken"""
    regs, fl = st
    if fl is None:
        return st
    v = vrefine(regs[fl[0]], fl[1], zval)
    if v is False:
        return False
    if v is regs[fl[0]]:
        return st
    r = list(regs)
    r[fl[0]] = v
    return (tuple(r), fl)


def refine_reg(st, reg, equal):
    regs, fl = st
    v = vrefine(regs[reg], 0, equal)
    if v is False:
        return False
    if v is regs[reg]:
        return st
    r = list(regs)
    r[reg] = v
    return (tuple(r), fl)


# ---- sites

def proved(st, reg, off, size):
    regs = st[0]
    v = regs[reg]
    sp = regs[31]
    if v is None or sp is None or v[0] != "p" or sp[0] != "p" or sp[1] != sp[2]:
        return False
    return v[1] + off >= sp[1] and v[2] + off + size <= 0


class Fn:
    """one function's lines, read once"""

    def __init__(self, lines):
        self.lines = lines
        n = len(lines)
        depth = 0
        self.depth0 = [0] * n
        self.interior = [False] * n
        self.end = n
        for i, line in enumerate(lines):
            self.depth0[i] = depth
            if "{" in line or "}" in line:
                o = line.count("{")
                c = line.count("}")
                self.interior[i] = depth > 1 or o != c
                depth += o - c
                if depth <= 0 and i > 0:
                    self.end = i + 1
                    break
            else:
                self.interior[i] = depth > 1
        self.n = self.end

    def supported(self):
        for i in range(1, self.n):
            if self.interior[i] and ("goto" in self.lines[i] or LABEL.match(self.lines[i])):
                return False
        return True


def analyze(lines, joins):
    """{line index: the offsets of the stores of the line to turn into their _sp variants (each by its own proof), or "del" for a group mark} of one function"""
    fn = Fn(lines)
    n = fn.n
    if n < 3 or not fn.supported():
        return {}
    ops = [None] * n
    leaders = {1}
    for i in range(1, n):
        line = lines[i]
        if "L_" in line and LABEL.match(line):
            leaders.add(i)
        if not fn.interior[i] or fn.depth0[i] <= 1:
            if "goto" in line or "return" in line or "TAILCALL" in line or "IJUMP" in line:
                leaders.add(i + 1)
    order = sorted(x for x in leaders if x < n)
    ends = order[1:] + [n - 1]       # (the closing brace is no block's line)
    label_block = {}
    for k, s in enumerate(order):
        m = LABEL.match(lines[s]) if s < n else None
        if m:
            label_block[m.group(1)] = k

    def op(i):
        o = ops[i]
        if o is None:
            o = ops[i] = line_op(lines[i])
        return o

    def flow(i):
        """(targets, falls through, branch refine) of the top-level line i"""
        line = lines[i]
        if fn.interior[i]:
            return (), True, None
        gotos = GOTO.findall(line)
        s = line.strip()
        unconditional = False
        if "switch" in s:
            unconditional = "default:" in s and "return" in s.split("default:", 1)[1]
        elif not IF.search(s):
            unconditional = bool(gotos) or "return" in s or "TAILCALL" in s or "IJUMP" in s
        ref = None
        m = BR_Z.match(s)
        if m:
            ref = ("z", m.group(1) != "!")
        else:
            m = BR_R.match(s)
            if m:
                ref = ("r", int(m.group(1)), m.group(2) == "==")
        return gotos, not unconditional, ref

    nb = len(order)
    inst = [None] * nb
    cnt = [0] * nb
    entry = (tuple([None] * 31 + [("p", 0, 0, 0)]), None)
    inst[0] = entry
    work = deque([0])
    queued = {0}
    limit = max(joins, 2)

    def push(k, st):
        old = inst[k]
        if old is None:
            inst[k] = st
        else:
            new = sjoin(old, st)
            if new == old:
                return
            cnt[k] += 1
            if cnt[k] > limit:      # (a block that keeps changing: what changes is unknown from here on)
                regs = tuple(a if a == b else None for a, b in zip(old[0], new[0]))
                new = (regs, old[1] if old[1] == new[1] else None)
                if new == old:
                    return
            inst[k] = new
        if k not in queued:
            queued.add(k)
            work.append(k)

    def run_block(k, st, record=None):
        s, e = order[k], ends[k]
        i = s
        while i < e:
            if record is not None:
                record(i, st)
            o = op(i)
            nst = step(st, o)
            st = sjoin(st, nst) if fn.interior[i] else nst
            i += 1
        return st

    guard = 0
    while work:
        k = work.popleft()
        queued.discard(k)
        guard += 1
        if guard > 200000:
            return {}
        st = run_block(k, inst[k])
        last = ends[k] - 1
        targets, falls, ref = flow(last) if ends[k] > order[k] else ((), True, None)
        # (the last line's own effect is in st; its edges)
        taken = st
        fall = st
        if ref is not None:
            if ref[0] == "z":
                taken = refine(st, ref[1])
                fall = refine(st, not ref[1])
            else:
                taken = refine_reg(st, ref[1], ref[2])
                fall = refine_reg(st, ref[1], not ref[2])
        for t in targets:
            j = label_block.get(t)
            if j is None:
                return {}      # (a label the text does not have here: not this pass's)
            if taken is not False:
                push(j, taken)
        if falls and k + 1 < nb and fall is not False:
            push(k + 1, fall)
    out = {}
    for k in range(nb):
        if inst[k] is None:
            continue

        def record(i, st, out=out):
            line = lines[i]
            if "recomp_st" not in line and "A64_MARK((" not in line:
                return
            m = MARK_LINE.match(line)
            if m:
                if proved(st, int(m.group(1)), int(m.group(2)), int(m.group(3))):
                    out[i] = "del"
                return
            if "for" in line or "while" in line:
                return
            o = op(i)
            writes = o[1] if o[0] == "gen" else set()
            cut = []
            for sm in MG_STORE.finditer(line):
                p = a64_lift.mg_parse_store(line, sm)
                if p is None:
                    continue
                reg, off, size = p
                if reg in writes and not _bound(line, sm, reg):
                    continue
                if proved(st, reg, off, size):
                    cut.append(sm.start())
            if cut:
                out[i] = cut
        run_block(k, inst[k], record)
    return out


def _bound(line, sm, reg):
    """the store's address was bound to a local at the start of its line (`{ uint64_t _b=c->x[R]; int64_t _o=` / `{ uint64_t _a=c->x[R];`),
    so a write to R later in the line does not change it"""
    rest = line[sm.end():].lstrip("(")
    if rest.startswith("c->x["):
        return False
    s = line.lstrip()
    return s.startswith("{ uint64_t _b=c->x[%d]; int64_t _o=" % reg) or s.startswith("{ uint64_t _a=c->x[%d]" % reg)


def rewrite_function(lines, st, joins):
    todo = analyze(lines, joins)
    if not todo:
        return lines
    out = []
    for i, line in enumerate(lines):
        t = todo.get(i)
        if t is None:
            out.append(line)
        elif t == "del":
            st["marks_dropped"] = st.get("marks_dropped", 0) + 1
        else:
            for a in sorted(t, reverse=True):
                m = MG_STORE.match(line, a)
                line = line[:m.start()] + "recomp_%s_sp(c," % m.group(1) + line[m.end():]
            st["stores_dropped"] = st.get("stores_dropped", 0) + len(t)
            out.append(line)
    return out


CANDIDATE = re.compile(r"recomp_(?:store8|store16|store32|store64|stp32|stp64)\(c,|A64_MARK\(\(c->x\[")


def alias_text(text, stats=None):
    """text (C of lifted functions) with the page marks left out where the store provably lies in the function's own frame"""
    st = stats if stats is not None else {}
    st.setdefault("stores_dropped", 0)
    st.setdefault("marks_dropped", 0)
    if not on() or "c->x[31]" not in text or not CANDIDATE.search(text):
        return text
    starts = [0] + [m.start() + 1 for m in MG_HEAD.finditer(text)]
    starts.append(len(text))
    held = _protected()
    joins = max_joins()
    out = []
    for a, b in zip(starts, starts[1:]):
        part = text[a:b]
        if not HEAD_DEF.match(part.split("\n", 1)[0]) or "c->x[31]" not in part or not CANDIDATE.search(part) or (
                "_ = c->x[" in part and a64_lift.MG_LOCAL.search(part)):
            out.append(part)
            continue
        h = HEAD_DEF.match(part.split("\n", 1)[0])
        if held and h.group(1) in held:
            st["sp_held"] = st.get("sp_held", 0) + 1
            out.append(part)
            continue
        lines = part.split("\n")
        new = rewrite_function(lines, st, joins)
        out.append("\n".join(new) if new is not lines else part)
    return "".join(out)


def _protected():
    import markalias
    return markalias.protected()


def alias_files(paths, stats=None):
    """alias_text over C files, in place. The files changed"""
    if not on():
        return 0
    changed = 0
    for path in paths:
        with open(path, encoding="utf-8", newline="") as f:
            text = f.read()
        new = alias_text(text, stats)
        if new != text:
            with open(path, "w", encoding="utf-8", newline="") as f:
                f.write(new)
            changed += 1
    return changed
