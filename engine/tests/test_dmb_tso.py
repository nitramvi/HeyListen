# Copyright (C) 2026 Sacrappy
"""LOADS1 A64_DMB_TSO: DMB with a load or store option (ISHLD, ISHST, LD, ST and the OSH / NSH forms) lifts to a compiler barrier
only; DMB ISH / SY / OSH / NSH, DSB and ISB keep the kit's recomp_barrier (the store-to-load ordering TSO does not give).
Usage: python -I tests/test_dmb_tso.py"""
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "nx2"))
sys.path.insert(0, os.path.join(HERE, "..", "third_party", "a64-kit", "lift"))
import insn  # noqa: E402

FENCE = "__atomic_signal_fence(__ATOMIC_SEQ_CST);"
NAMES = {0x1: "oshld", 0x2: "oshst", 0x3: "osh", 0x5: "nshld", 0x6: "nshst", 0x7: "nsh", 0x9: "ishld", 0xA: "ishst", 0xB: "ish",
         0xD: "ld", 0xE: "st", 0xF: "sy"}


def check():
    os.environ.pop("A64_DMB_TSO", None)
    weak = {0x1, 0x2, 0x5, 0x6, 0x9, 0xA, 0xD, 0xE}
    for crm, name in NAMES.items():
        w = 0xD50330BF | (crm << 8)
        got = insn.emit(w)
        if crm in weak:
            assert got == FENCE, "dmb %s: %r" % (name, got)
        else:
            assert got is None, "dmb %s must stay the kit's full barrier: %r" % (name, got)
    # DSB (op2 = 4) and ISB (op2 = 6) of every option are not touched, nor CLREX (op2 = 2)
    for crm in range(16):
        for op2 in (4, 6, 2):
            w = 0xD503301F | (crm << 8) | (op2 << 5)
            assert insn.emit(w) is None, hex(w)
    os.environ["A64_DMB_TSO"] = "0"
    for crm in weak:
        assert insn.emit(0xD50330BF | (crm << 8)) is None
    os.environ["A64_DMB_TSO"] = "bogus"
    try:
        insn.emit(0xD50330BF | (0x9 << 8))
    except SystemExit:
        pass
    else:
        raise AssertionError("A64_DMB_TSO=bogus accepted")
    os.environ.pop("A64_DMB_TSO", None)
    # a fence ends a store run for the mark grouping (an unknown call-like token): not one of MG_PLAIN's
    import a64_lift
    assert not a64_lift.MG_PLAIN.match("__atomic_signal_fence"), "the mark grouping would move marks across the fence"
    print("test_dmb_tso: ok")


if __name__ == "__main__":
    check()
