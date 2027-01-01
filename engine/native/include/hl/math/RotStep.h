// Copyright (C) 2026 Sacrappy
// Additional terms under GNU GPL v3 section 7(b): see ADDITIONAL-TERMS.md

// HeyListen native engine: the game's angular-step integrator at 0x814f6c60 (NATIVE batch 2, group g12; docs/native-engine/b2-g12.md).
// One entry (0x50 bytes) of an array is advanced by a step dt from a parameter record: three angles (floats at +0x20, +0x24, +0x28 of the
// record) are turned into fixed point (times 2^32 / 2 pi), the top byte indexes a 256-entry table of 4 floats, the low 24 bits are the
// fraction between two entries (a fused multiply-add each), and the three interpolated pairs are combined into a rotation increment
// (two vectors of three lanes) added, times dt, to the entry's +0x20 and +0x30 vectors. Then, by one flag of the owner:
//  - plain: the entry's +0x00 and +0x10 vectors get the record's +4..+0x0c and +0x10..+0x18 triples times dt added;
//  - damped: the +0x00 vector is multiplied lane by lane by the record's three floats raised to the power dt (the game's powf, kept
//    translated: a callback) with the entry's 0.00001 test of the float at +0x44 selecting the entry's own vector or a 16-byte constant
//    of the game; the +0x10 vector as in the plain case.
// Both: the entry's word at +0x40 becomes (its word) | ~(the record's first word), and the float at +0x44 becomes dt + itself (also the
// function's float result).
#ifndef HL_MATH_ROTSTEP_H
#define HL_MATH_ROTSTEP_H

#include <cstdint>

namespace hl::math {

struct RotStepArgs {
    const uint8_t* rec;    // the entry (0x48 bytes read)
    const uint8_t* p;      // the parameter record (0x2c bytes read)
    const uint8_t* tbl;    // the table of 256 entries of 16 bytes
    const uint8_t* ident;  // the game's 16-byte vector for a small |float at +0x44| (read only by a damped call)
    bool damped;           // bit 0 of the owner's byte at +0xc
    float dt;
    bool fz;               // the guest's FPCR.FZ (no other FPCR bit may be set: the caller declines)
    void* user;
    float (*powf)(void* user, float x, float y);   // the game's powf (translated), or null when damped is false
};

struct RotStepOut {
    float v00[4], v10[4], v20[4], v30[4];   // the 16-byte vectors stored at +0x00, +0x10, +0x20, +0x30
    uint32_t w40;
    float s44;   // stored at +0x44, and the function's result in s0
};

// 0: *o is the answer; 2: a value outside the exact rules (the callback may have run: it writes nothing live)
int rot_step(const RotStepArgs& a, RotStepOut& o);

}   // namespace hl::math

#endif
