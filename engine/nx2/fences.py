# Copyright (C) 2026 Sacrappy
"""(FENCE1) Full fences that the x86 memory model makes redundant, taken out of the finished C text, each pass behind its own switch.

Every DMB ISH / SY / OSH / NSH, DSB and ISB of the guest lifts to `recomp_barrier();` (the kit: a call and a locked `or`, a full fence). x86-64
(TSO) never reorders a load with a later load or store, nor a store with a later store; the one reordering is STORE -> LOAD. So a full fence
orders something the hardware does not already order only for a pair (an earlier store S, a later load L). The passes below take the fence out
(`__atomic_signal_fence(__ATOMIC_SEQ_CST);`: all memory for the compiler, no instruction, as A64_DMB_TSO's DMB LD / ST) where, for every such
pair, something else orders it. Nothing here weakens what the lift guarantees to the other thread: the same pairs stay ordered, by an instruction
that is there anyway.

State of the analysis, per program point: DIRTY = "a guest store of this thread may still sit in the store buffer, unordered with a later load";
CLEAN = "none can" (the previous full fence or locked instruction made the thread's earlier stores visible, and no store came since).

(a) A64_FENCE_IDLE (default 1): forward dataflow over the function's CFG. A fence reached in the CLEAN state on EVERY path orders nothing: any
    store S before it is before the earlier full fence F0 (a locked `or`, which x86 does not reorder with earlier stores nor with later loads), and
    no store lies between F0 and the fence, so for every pair (S, L) the order S < F0 < L holds already. After a (kept) fence the state is CLEAN.
    Entry of the function, a call, a poll (A64_POLL may call a64_poll), an indirect call and every token this pass does not know are DIRTY:
    anything may have been stored there. A join is DIRTY if either side is.
(b) A64_FENCE_AFTER_LOCKED (default 1): a locked read-modify-write (LDADD, SWP, CAS ... lifted to a seq_cst __atomic_fetch_* / exchange /
    compare_exchange: lock xadd, xchg, lock cmpxchg) and a seq_cst __atomic_store_n (STLR: xchg) also leave the state CLEAN: x86 does not
    reorder loads or stores with a locked instruction, and it drains the store buffer. So `ldadd; dmb ish` and `stlr; dmb ish` lose the fence.
    (A64_MARK's flag store that follows such an instruction is the host's page mark, not guest memory: no guest load is ordered against it,
    and the mark's own order against the guest's data store is store -> store, which TSO keeps.)
(c) A64_FENCE_BEFORE_LOCKED (default 1): backward dataflow. A fence whose next load, call or other unknown token on EVERY path comes after a
    locked instruction (stores in between do not matter) orders nothing more: for a pair (S before the fence, L after it) the locked instruction X
    lies between them in program order, and x86 orders S < X < L; a store between the fence and X is ordered after S by store -> store and
    load -> store. A fence in this set does NOT make the state CLEAN for pass (a) (it is not executed).
Only locked read-modify-writes count as the barrier in (c), never another fence, so no elided fence relies on one that is elided too.

Where a pass is not sure it keeps the fence: a function with a label inside a block, a goto to an unknown label, a comment that does not close,
a fence on a line with a
conditional (the fence may not run; its line is not a straight line), a locked instruction on such a line (it may not run: no CLEAN from it).

A function the native units gate or hook (nx2/hl_gates.py) is treated like any other: its recorded hash is of its text as the lift wrote it, and
hl_gates.text_hash reads this pass's marker (`/*fe*/` after the compiler barrier) as the fence it replaced, so no hash changes, on this machine or on
the ones whose lift differs (the culling job's f_800998a0 has two recorded hashes). The hooks' own lines (a probe or a wake call after an atomic) are
host calls that store no guest memory; they are put in after this pass and change none of its proofs.

Running the pass again changes nothing (what it removed does not come back, and a compiler barrier is no store, no load, no call to it).
"""
import os
import re

import a64_lift

FENCE = "recomp_barrier();"
# (the marker is what nx2/hl_gates.py's text_hash turns back into FENCE: a gated function's recorded hash is of the text as the lift wrote it
# before this pass, so the pass changes no hash, on this machine or on the others whose lift differs)
SIGNAL = "__atomic_signal_fence(__ATOMIC_SEQ_CST); /*fe*/"
FENCE_RX = re.compile(r"(?<![\w])recomp_barrier\(\);")
HEAD = re.compile(r"^void (f_[0-9a-f]+)\(.*\)\s*\{\s*$")
LABEL = re.compile(r"\bL_[0-9a-f]{8}\s*:")
LABEL_START = re.compile(r"^\s*L_[0-9a-f]{8}\s*:")
GOTO = re.compile(r"\bgoto\s+(L_[0-9a-f]{8})\s*;")
ANY_GOTO = re.compile(r"\bgoto\b")
STRING = re.compile(r'"(?:\\.|[^"\\])*"')
COMMENT = re.compile(r"/\*.*?\*/")
# a line is straight when everything on it runs, once, in order
COND = re.compile(r"\bif\b|\belse\b|\?|\bfor\b|\bwhile\b|\bswitch\b|\bcase\b|\bdo\b|&&|\|\||\bgoto\b|\breturn\b|\bTAILCALL\b")
CALL = re.compile(r"\b([A-Za-z_]\w*)\s*\(")
# a node that ends the flow: its last statement is a return, a goto or a tail call and nothing on it is conditional
END_STMT = re.compile(r"(?:\breturn\s*;|\bgoto\s+L_[0-9a-f]{8}\s*;|\bTAILCALL\s*\([^;]*\)\s*;)\s*\}*\s*\Z")
EXIT = re.compile(r"\breturn\b|\bTAILCALL\b")
COND_NO_GOTO = re.compile(r"\bif\b|\belse\b|\?|\bfor\b|\bwhile\b|\bswitch\b|\bcase\b|\bdo\b|&&|\|\|")

STORE_TOK = re.compile(r"recomp_(?:store|stp)(?:8|16|32|64)(?:_sp|_lr)?\Z")
LOAD_TOK = re.compile(r"(?:recomp_(?:load|ldp)(?:8|16|32|64)(?:_sp|_lr)?|a64_vld16|a64_bk_ld(?:q|64|32)|__atomic_load_n|__atomic_load)\Z")
LOCK_TOK = re.compile(r"__atomic_(?:fetch_\w+|\w+_fetch|exchange_n|exchange|compare_exchange_n|compare_exchange)\Z")
# call-like tokens that touch no guest memory: keywords, values, and the helpers that compute on registers (MG_PLAIN's, less its stores and loads, and
# the vector helpers of a64_fpx.h, which work on the context's registers)
PURE_TOK = re.compile(r"(?:if|for|while|switch|sizeof|__builtin_expect|__builtin_add_overflow|__builtin_sub_overflow|__builtin_mul_overflow|"
                      r"__builtin_clz|__builtin_clzll|__builtin_ctz|__builtin_ctzll|__builtin_popcount|__builtin_popcountll|"
                      r"__builtin_bswap16|__builtin_bswap32|__builtin_bswap64|__builtin_fabsf|__builtin_fabs|"
                      r"UINT64_C|INT64_C|UINT32_C|INT32_C|fabsf|fabs|A64_MARK|A64_PTR|__atomic_signal_fence|recomp_cntpct|"
                      r"RECOMP_LIKELY|RECOMP_UNLIKELY|RECOMP_FPX_OPEN|A64_NAT_OPEN_BK|A64_BK_PROBE|A64_BK_L4|A64_OPAQUE|"
                      r"recomp_(?:fixed_to_fp|fp_to_fixed|fp_to_int|fp_estimate|umulh|smulh|aes_sbox)|"
                      r"a64_(?:vset64|vset128|vset_lo|vst16|vdup|tbl1|fcmp32|fcmp32k|fcmp64|fcmp64k|vfcmp)|A64_EXT16|"
                      r"a64_(?:v?fpx_\w+|nat_\w+|vfx_\w+|bk_\w+)|"
                      r"_mm_(?!store|stream|maskmove)\w+)\Z")
MEM_TOK = re.compile(r"(?:memcpy|memset|memmove)\Z")
PTR_DECL = re.compile(r"\*\s*_p\s*=\s*\([\w\s]+\*\)\s*A64_PTR\(_a\)\s*;")
DEREF = re.compile(r"\*\s*_p\b|\b_p\s*\[|\*\s*\(\s*[\w\s]+\*\s*\)\s*A64_PTR")


def _value(name, v):
    v = v.strip().lower()
    if v in ("", "1", "on", "true", "yes"):
        return True
    if v in ("0", "off", "false", "no"):
        return False
    raise SystemExit("%s=%s: 1 or 0" % (name, v))


def on_a():
    # A64_FENCE_IDLE (lift time, so in the lift key; on unless 0): a full fence (DMB ISH / SY, DSB, ISB) that no guest store can precede since the last full fence or locked instruction, on any path, becomes a compiler barrier (nx2/fences.py); 0 keeps recomp_barrier
    return _value("A64_FENCE_IDLE", os.environ.get("A64_FENCE_IDLE", "1"))


def on_b():
    # A64_FENCE_AFTER_LOCKED (lift time, so in the lift key; on unless 0): a locked instruction (LDADD, SWP, CAS, STLR: lock xadd, xchg, lock cmpxchg) counts as a full fence for A64_FENCE_IDLE, so the DMB ISH right after it becomes a compiler barrier; 0 keeps recomp_barrier there
    return _value("A64_FENCE_AFTER_LOCKED", os.environ.get("A64_FENCE_AFTER_LOCKED", "1"))


def on_c():
    # A64_FENCE_BEFORE_LOCKED (lift time, so in the lift key; on unless 0): a full fence whose next load, call or unknown token on every path comes after a locked instruction becomes a compiler barrier (the locked instruction orders what the fence would); 0 keeps recomp_barrier
    return _value("A64_FENCE_BEFORE_LOCKED", os.environ.get("A64_FENCE_BEFORE_LOCKED", "1"))


def any_on():
    return on_a() or on_b() or on_c()


def _balanced_end(text, i):
    """index just past the parenthesis that closes the one at text[i], or -1"""
    d = 0
    for j in range(i, len(text)):
        ch = text[j]
        if ch == "(":
            d += 1
        elif ch == ")":
            d -= 1
            if d == 0:
                return j + 1
    return -1


# events of a node, in the order of the text: ("S",) a guest store or an unknown effect (DIRTY); ("U",) a call-like unknown (DIRTY, and a read for
# pass (c)); ("R",) a guest load; ("X",) a locked instruction; ("F", start, end) a fence statement
def events(text):
    """(list of events, straight) of a node's text (comments and strings already out)"""
    ev = []
    spans = []     # call spans of recognised atomics and copies (their A64_PTR is the access they make)
    straight = COND.search(text) is None
    pos = []       # (offset, event)
    for m in CALL.finditer(text):
        name = m.group(1)
        at = m.start()
        if name in ("if", "for", "while", "switch", "sizeof"):
            continue
        if STORE_TOK.match(name):
            pos.append((at, ("S",)))
        elif LOAD_TOK.match(name):
            end = _balanced_end(text, m.end() - 1)
            if name.startswith("__atomic"):
                spans.append((at, end))
            pos.append((at, ("R",)))
        elif name == "__atomic_store_n" or name == "__atomic_store":
            end = _balanced_end(text, m.end() - 1)
            spans.append((at, end))
            body = text[m.end():end] if end > 0 else ""
            pos.append((at, ("X",) if "__ATOMIC_SEQ_CST" in body else ("S",)))
        elif LOCK_TOK.match(name):
            end = _balanced_end(text, m.end() - 1)
            spans.append((at, end))
            body = text[m.end():end] if end > 0 else ""
            # (x86 locks every read-modify-write; a seq_cst one is also the order the kit asks for. Others: a store, to be safe)
            pos.append((at, ("X",) if "__ATOMIC_SEQ_CST" in body else ("S",)))
        elif MEM_TOK.match(name):
            end = _balanced_end(text, m.end() - 1)
            body = text[m.end():end] if end > 0 else ""
            spans.append((at, end))
            if "A64_PTR" in body or end < 0:
                pos.append((at, ("S",)))
        elif name == "recomp_barrier":
            if text.startswith("();", m.end() - 1):
                pos.append((at, ("F", at, at + len(FENCE))))
            else:
                pos.append((at, ("U",)))
        elif PURE_TOK.match(name):
            continue
        else:
            pos.append((at, ("U",)))
    # an A64_PTR the recognised calls above do not contain is a raw access: unknown. The pointer's own declaration is not an access.
    rest = PTR_DECL.sub(lambda m: " " * len(m.group(0)), text)
    if "A64_PTR" in rest:
        for m in re.finditer(r"A64_PTR", rest):
            if not any(a <= m.start() < b for a, b in spans if b > 0):
                pos.append((m.start(), ("U",)))
    if DEREF.search(PTR_DECL.sub("", text)):
        pos.append((0, ("U",)))
    pos.sort(key=lambda p: p[0])
    ev = [e for _, e in pos]
    return ev, straight


class Node:
    __slots__ = ("lines", "text", "ev", "straight", "succ", "label", "end", "exits")

    def __init__(self, lines):
        self.lines = lines
        self.text = "\n".join(lines)
        self.ev = []
        self.straight = False
        self.succ = []
        self.label = None
        self.end = False
        self.exits = False


def clean_text(line):
    """a line without its comments and strings (None: a comment that does not close here)"""
    if line.lstrip().startswith("#"):
        return ""      # (#if A64_BK ... #endif of the FP blocks: both variants' text is looked at, the lines themselves are inert)
    line = STRING.sub('""', line)
    line = COMMENT.sub(" ", line)
    if "/*" in line or "*/" in line or "//" in line:
        return None
    return line


def build(lines):
    """the nodes of a function body (its lines, head and closing brace not included), or None when the text has a shape this pass does not follow"""
    nodes = []
    cur = []
    depth = 0
    for raw in lines:
        t = clean_text(raw)
        if t is None:
            return None
        if depth == 0 and not cur:
            cur = [t]
        else:
            cur.append(t)
        depth += t.count("{") - t.count("}")
        if depth < 0:
            return None
        if depth == 0:
            nodes.append(Node(cur))
            cur = []
    if cur:
        return None
    labels = {}
    for i, n in enumerate(nodes):
        first = n.lines[0]
        m = LABEL_START.match(first)
        if m:
            n.label = first.split(":")[0].strip()
            labels[n.label] = i
        # a label anywhere else (inside a block, or after a statement) is a jump target this pass does not follow
        body = first[m.end():] if m else first
        rest = "\n".join([body] + n.lines[1:])
        if LABEL.search(rest):
            return None
    for i, n in enumerate(nodes):
        t = n.text
        gotos = GOTO.findall(t)
        if len(ANY_GOTO.findall(t)) != len(gotos):
            return None
        n.ev, n.straight = events(t)
        succ = set()
        for g in gotos:
            if g not in labels:
                return None
            succ.add(labels[g])
        stripped = t.strip()
        ends = False
        if END_STMT.search(stripped) and COND_NO_GOTO.search(stripped) is None:
            ends = True
        elif "switch" in stripped and "default" in stripped and "break" not in stripped and END_STMT.search(stripped):
            ends = True
        n.end = ends
        n.exits = EXIT.search(t) is not None
        if not ends and i + 1 < len(nodes):
            succ.add(i + 1)
        n.succ = sorted(succ)
    return nodes


def forward(nodes, use_fences, use_locked, skip):
    """in-state (True = DIRTY) of each node. skip: the fence nodes that are not clearing (elided by pass (c))"""
    n = len(nodes)
    inn = [False] * n
    inn[0] = True
    # a labelled node that no path from the entry reaches may be entered some way this pass does not see: DIRTY. An unlabelled one is only reached
    # by falling through from a node before it
    live = {0}
    todo = [0]
    while todo:
        for j in nodes[todo.pop()].succ:
            if j not in live:
                live.add(j)
                todo.append(j)
    seeds = [0] + [i for i in range(n) if i not in live and nodes[i].label]
    for i in seeds:
        inn[i] = True
    reached = set(seeds)
    work = list(seeds)
    inq = set(work)
    while work:
        i = work.pop(0)
        inq.discard(i)
        s = inn[i]
        nd = nodes[i]
        for e in nd.ev:
            k = e[0]
            if k in ("S", "U"):
                s = True
            elif k == "X" and use_locked and nd.straight:
                s = False
            elif k == "F" and use_fences and nd.straight and (i, e[1]) not in skip:
                s = False
        for j in nd.succ:
            push = False
            if j not in reached:
                reached.add(j)
                push = True
            if s and not inn[j]:
                inn[j] = True
                push = True
            if push and j not in inq:
                work.append(j)
                inq.add(j)
    return inn, reached


def fence_states(nodes, inn, reached, use_fences, use_locked, skip):
    """for each straight fence statement (node, start offset): the state just before it (True = DIRTY)"""
    out = {}
    for i, nd in enumerate(nodes):
        if i not in reached:
            continue      # (code no path reaches: its fences stay)
        s = inn[i]
        for e in nd.ev:
            k = e[0]
            if k in ("S", "U"):
                s = True
            elif k == "X" and use_locked and nd.straight:
                s = False
            elif k == "F":
                if nd.straight:
                    out[(i, e[1])] = s
                    if use_fences and (i, e[1]) not in skip:
                        s = False
    return out


def backward(nodes):
    """for each straight fence statement: True when on every path its next load or unknown comes after a locked instruction"""
    n = len(nodes)
    # B_in of a node: True = every path from its start meets a locked instruction before any load, call or exit
    bin_ = [True] * n
    work = list(range(n - 1, -1, -1))
    inq = set(work)
    preds = [[] for _ in range(n)]
    for i, nd in enumerate(nodes):
        for j in nd.succ:
            preds[j].append(i)

    def out_of(i):
        nd = nodes[i]
        if nd.exits or not nd.succ:
            return False            # (may leave the function: what the caller does next is unknown)
        return all(bin_[j] for j in nd.succ)

    def transfer(i, b, record=None):
        nd = nodes[i]
        if nd.straight:
            for e in reversed(nd.ev):
                k = e[0]
                if k in ("R", "U"):
                    b = False
                elif k == "F":
                    if record is not None:
                        record[(i, e[1])] = b      # (another fence is not a load: it does not change the question)
                elif k == "X":
                    b = True
        else:
            for e in nd.ev:
                if e[0] in ("R", "U"):
                    b = False
        return b

    while work:
        i = work.pop(0)
        inq.discard(i)
        nb = transfer(i, out_of(i))
        if nb != bin_[i]:
            bin_[i] = nb
            for p in preds[i]:
                if p not in inq:
                    work.append(p)
                    inq.add(p)
    rec = {}
    for i in range(n):
        transfer(i, out_of(i), rec)
    return rec


def process_function(lines, stats):
    """the function's body lines with its redundant fences replaced; the lines themselves when nothing changes"""
    if not any(FENCE in ln for ln in lines):
        return lines
    nodes = build(lines)
    stats["fence_functions"] = stats.get("fence_functions", 0) + 1
    if nodes is None:
        stats["fence_bailed"] = stats.get("fence_bailed", 0) + 1
        return lines
    sites = [(i, e[1], e[2]) for i, nd in enumerate(nodes) for e in nd.ev if e[0] == "F"]
    stats["fence_fences"] = stats.get("fence_fences", 0) + len(sites)
    skip = set()
    drop = set()
    if on_c():
        rec = backward(nodes)
        for key, b in rec.items():
            if b:
                skip.add(key)
                drop.add(key)
    n_c = len(drop)
    la, lb = on_a(), on_b()
    by_a = set()
    by_ab = set()
    if la or lb:
        inn, reached = forward(nodes, la, lb, skip)
        st = fence_states(nodes, inn, reached, la, lb, skip)
        for key, dirty in st.items():
            if not dirty:
                by_ab.add(key)
        if lb and la:
            inn_a, reached_a = forward(nodes, True, False, skip)
            st_a = fence_states(nodes, inn_a, reached_a, True, False, skip)
            by_a = {key for key, dirty in st_a.items() if not dirty}
        elif la:
            by_a = set(by_ab)
        drop |= by_ab
    stats["fence_by_c"] = stats.get("fence_by_c", 0) + n_c
    stats["fence_by_a"] = stats.get("fence_by_a", 0) + len(by_a - skip)
    stats["fence_by_b"] = stats.get("fence_by_b", 0) + len(by_ab - by_a - skip)
    stats["fence_elided"] = stats.get("fence_elided", 0) + len(drop)
    if not drop:
        return lines
    # rewrite: node texts by offsets (descending, so earlier offsets stay valid)
    out = list(lines)
    # map nodes back to the raw lines: nodes were built in order from the same lines
    idx = 0
    starts = []
    for nd in nodes:
        starts.append(idx)
        idx += len(nd.lines)
    by_node = {}
    for (i, off) in drop:
        by_node.setdefault(i, []).append(off)
    for i, offs in by_node.items():
        nd = nodes[i]
        # offsets are into nd.text (cleaned); the raw lines differ only where a comment or a string was; find the fence by order among the node's fences
        raw = "\n".join(lines[starts[i]:starts[i] + len(nd.lines)])
        raw_pos = [m.start() for m in FENCE_RX.finditer(raw)]
        clean_pos = [e[1] for e in nd.ev if e[0] == "F"]
        if len(raw_pos) != len(clean_pos):
            stats["fence_mismatch"] = stats.get("fence_mismatch", 0) + 1
            continue
        for off in sorted(offs, reverse=True):
            k = clean_pos.index(off)
            a = raw_pos[k]
            raw = raw[:a] + SIGNAL + raw[a + len(FENCE):]
        new = raw.split("\n")
        out[starts[i]:starts[i] + len(nd.lines)] = new
    return out


def fence_text(text, stats=None):
    """text (C of lifted functions) with the redundant fences replaced by compiler barriers"""
    st = stats if stats is not None else {}
    if not any_on() or FENCE not in text:
        return text
    lines = text.split("\n")
    n = len(lines)
    fence_at = [k for k, ln in enumerate(lines) if FENCE in ln]
    heads = [k for k, ln in enumerate(lines) if ln.startswith("void f_") and HEAD.match(ln)]
    out = []
    i = 0          # next line to copy
    fi = 0         # index into fence_at
    for hk, h in enumerate(heads):
        if h < i:
            continue
        end_hint = heads[hk + 1] if hk + 1 < len(heads) else n
        while fi < len(fence_at) and fence_at[fi] < h:
            fi += 1
        if fi >= len(fence_at) or fence_at[fi] >= end_hint:
            continue            # (no fence between this head and the next: copied as it is)
        # (the function ends where its braces close: an FP block's lines at column 0 close blocks of the body, so "the next }" is not the end)
        depth = 1
        j = h + 1
        while j < n:
            t = clean_text(lines[j])
            if t is None:
                depth = -1
                break
            depth += t.count("{") - t.count("}")
            if depth <= 0:
                break
            j += 1
        if j >= n or depth != 0 or lines[j] != "}":
            st["fence_bailed"] = st.get("fence_bailed", 0) + 1       # (a shape this pass does not follow: left as it is)
            continue
        m = HEAD.match(lines[h])
        out.extend(lines[i:h + 1])
        out.extend(process_function(lines[h + 1:j], st))
        out.append(lines[j])
        i = j + 1
    out.extend(lines[i:])
    return "\n".join(out)


def fence_files(paths, stats=None):
    """fence_text over C files, in place. The files changed"""
    if not any_on():
        return 0
    changed = 0
    for path in paths:
        with open(path, encoding="utf-8", newline="") as f:
            text = f.read()
        new = fence_text(text, stats)
        if new != text:
            with open(path, "w", encoding="utf-8", newline="") as f:
                f.write(new)
            changed += 1
    return changed


def count_fences(paths):
    """(recomp_barrier calls left, compiler barriers written by this pass or the DMB LD / ST cut) in files"""
    left = 0
    for path in paths:
        with open(path, encoding="utf-8", errors="replace") as f:
            left += len(FENCE_RX.findall(f.read()))
    return left


def report(stats):
    if not stats.get("fence_fences") and not stats.get("fence_functions"):
        return ""
    return ("fences: %d recomp_barrier in %d functions (%d not followed), %d now compiler barriers (%d after a fence or with no store since, "
            "%d after a locked instruction, %d before one)" % (
                stats.get("fence_fences", 0), stats.get("fence_functions", 0), stats.get("fence_bailed", 0), stats.get("fence_elided", 0),
                stats.get("fence_by_a", 0), stats.get("fence_by_b", 0), stats.get("fence_by_c", 0)))
