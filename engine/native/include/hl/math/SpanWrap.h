// Copyright (C) 2026 Sacrappy

// HeyListen native engine: the key selection of the game's span step at 0x814ee4a0 (NATIVE batch 2, packet P12; docs/native-engine/b2-p12.md).
// The record holds a span [lo, hi] (floats at +0x18, +0x1c), an addend (+0x24), a scale (+0x20) and a period offset (+0x28), and a u16 of
// flags at +0x10. A key inside the span is passed on as it is. A key outside it is folded into the span by the mode of its side (flags
// bits 8-9 below, 12-13 above): mode 0 clamps to the end, mode 1 wraps (loop), mode 2 bounces (ping-pong, the parity of the whole periods),
// mode 3 wraps and adds the period offset to the addend once per period. The folded key goes to a table function (translated, a callback,
// chosen by bits 2-7 of the flags); its result r becomes r * scale + addend (span_result). Flags bit 14 hands the whole call on to the
// game's eval function (a tail call in the game: the host does that, this kernel only says so by the flags).
#ifndef HL_MATH_SPANWRAP_H
#define HL_MATH_SPANWRAP_H

#include <cstdint>

namespace hl::math {

struct SpanIn {
    uint16_t flags;   // the record's u16 at +0x10
    float lo, hi;     // +0x18, +0x1c
    float k;          // +0x28: the addend's change per whole period (mode 3 only)
    float addend;     // +0x24
    float t;          // the input key (s0)
};

struct SpanKey {
    float x;            // the key the table function gets (s0)
    float addend;       // the addend after the period change (s8)
    bool keep_upper;   // the key is the input itself: the upper lanes of v0 stay as they were at entry
};

// 1: answered; 2: declined (the values are outside the exact rules; nothing is decided)
int span_key(const SpanIn& in, SpanKey& out);

// the table function's result r: addend + r * scale, one rounding (the guest's FMADD Sd, Sn, Sm, Sa). TOTAL (hl/math/ArmFma.h): any bits,
// FZ as the caller's FPCR has it (default NaN mode off, round to nearest: the caller declines other FPCR bits); the bits of the result, and
// the flags to OR into FPSR. It runs after the table callback, where giving up is no longer possible.
uint32_t span_result(uint32_t r, uint32_t scale, uint32_t addend, bool fz, uint32_t* fpsr_flags);

}   // namespace hl::math

#endif
