// Copyright (C) 2026 Sacrappy
// Additional terms under GNU GPL v3 section 7(b): see ADDITIONAL-TERMS.md

// HeyListen native engine: two kernels of the game (NATIVE batch 2, packet P14 of TRIAGE1), written from what they compute:
//   cursor_locate  the interval of a sorted byte table that a key falls in, with a cursor kept between calls (0x814ef380)
//   range_select   the matching records of a two-level item table under a parameter block, as 0x2a-byte records (0x8168d7c0)
// Every float comparison goes through hl/math/Exact.h's Guard: a NaN, infinity or subnormal operand declines. A kernel returns
// 0 (answered: its outputs are the results) or 2 (declined: the translated function runs; the kernel wrote nothing). The kernels
// read guest memory only through the callback of HlB2P14Mem and store nothing.
#ifndef HL_MATH_RANGEKERNELS_H
#define HL_MATH_RANGEKERNELS_H

#include <cstddef>
#include <cstdint>

#include "hl/c/hl_b2p14.h"

namespace hl::math {

constexpr int kAnswered = 0;
constexpr int kDeclined = 2;

// keys: the table's n bytes plus the byte after them (the fast path of a cursor reads one past the last key). key: the input float.
// in: the cursor as the caller holds it. out: the cursor after the call. The result is the interval p with keys[p] <= floor(key) <
// keys[p + 1] (the last key for a key at or past it), and the cursor's stored shape.
int cursor_locate(const uint8_t* keys, uint32_t n, float key, const HlB2P14Cursor& in, HlB2P14Cursor& out);

// items: the array of count items, stride bytes apart. Each item is 0x30 bytes: its name pointer (+0), two sub-record arrays (+8 with
// count +0x10 and stride +0x14 for type 0; +0x18 with count +0x20 and stride +0x24 for type 1), its type (+0x28, 0 or 1; any other
// value is a fatal path of the guest and declines) and its id (+0x2c). Writes nothing; out receives the records to store.
int range_select(const HlB2P14Mem& mem, const HlB2P14Param& p, uint64_t items, int32_t count, int32_t stride, int32_t cap,
                 HlB2P14Out& out);

}   // namespace hl::math

#endif
