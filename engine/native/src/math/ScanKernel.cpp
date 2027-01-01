// Copyright (C) 2026 Sacrappy

/* HeyListen native engine: the candidate scan of NATIVE batch 2 packet P10 (guest 0x8027ce80), written from the guest's behaviour.

   The guest walks a range of records: the range (first and end word, both signed) is read from the record at item (12-byte
   stride); the element obj = table[i], table = the pointer at +0 of the entry at slot (0x18-byte stride) of the context's table;
   the end is read again after every element. obj is a candidate when it is not null, its byte +0x18 is 1, bit 0 of its byte +0x1a
   is 0, (word +0x30 & mask_b) and (word +0x38 & mask_a) are not 0, and the getter (0x81271130, returns the word +0x40 of obj)
   returns -1.

   A candidate makes three effects, in this order: the emit (0x812b9c10) appends a 16-byte slot to the list at the entry's end
   pointer (+8 of the entry, re-read after the call); obj goes to slot - 0x10; the score goes to slot - 8 and a zero word to slot - 4.
   The score is the callback's raw float when the context has a callback at +0x930 (the callback gets obj and a 24-byte record on
   the stack), else the dot product, with the floats a, b, c (the parameter struct's +0x60, +0x64, +0x68), s11 (+0x6c), q0..q3
   (obj's row at +0xa0), s9 (the float at obj's +0x50 pointer, or 0), s10 (obj's +0x28):
       p = { q0*a, q1*b, q2*c, q3*0 };  t = (p2 + p0) + (p3 + p1);  r = s10 + (s9 + (s11 + t));  score = r > 0 ? +0 : r.
   The clamp keeps -0 and passes NaN through (the guest's compare is false for it).

   Two passes, because a decline is possible only before the first effect: pass A reads everything, makes the getter calls (pure),
   and decides every float with Guard (ordinary inputs, results ordinary or an exact zero, as Exact.h states it); pass B makes the
   effects with what pass A recorded, re-reading the list and the end pointer where the guest does. Declines store nothing.
   A read or store that fails in pass B (the guest would fault there) returns HLB2P10_LOST.

   Not reproduced: the guest's reads of the range and the element between effects (pass A reads them first). A callee that changes
   what pass A read would show as a difference in the check build's replay, since every store is compared there. */
#include "hl/c/hl_b2p10.h"
#include "hl/math/Exact.h"

#include <cstdint>
#include <cstring>

namespace {

using hl::math::f32;
using hl::math::Guard;

constexpr int kMaxCandidates = 256;

struct Candidate {
    uint64_t obj;        // x23
    uint64_t sstruct;    // [blk]: the parameter struct
    uint64_t blk8;       // [blk + 8]: the callback record's third word
    uint64_t cb;         // [ctx + 0x930]: the callback, 0 for none
    uint64_t entry;      // [ctx + 0x50] + slot * 24: the entry whose list pointer the emit appends to
    uint32_t a, b, c, s11;   // the parameter struct's floats (bits) at +0x60, +0x64, +0x68, +0x6c
    HlB2P10Regs regs;    // v0 = c, v1 = the row, v9 = s9, v10 = s10, v11 = s11
    uint32_t score;      // the dot product's bits (unused with a callback)
};

inline bool rd(const HlB2P10Io *io, uint64_t a, void *p, uint64_t n) { return io->read(io->ctx, a, p, n) != 0; }
inline bool rd64(const HlB2P10Io *io, uint64_t a, uint64_t *v) { return rd(io, a, v, 8); }
inline bool rd32(const HlB2P10Io *io, uint64_t a, uint32_t *v) { return rd(io, a, v, 4); }
inline uint32_t lo32(uint64_t v) { return (uint32_t)v; }
inline uint32_t hi32(uint64_t v) { return (uint32_t)(v >> 32); }

/* the dot product of one candidate (the guest's order, see the header comment); false when a Guard gave up */
bool dot_score(const Candidate &k, uint32_t *out) {
    Guard g;
    const float q0 = f32(lo32(k.regs.v1[0])), q1 = f32(hi32(k.regs.v1[0]));
    const float q2 = f32(lo32(k.regs.v1[1])), q3 = f32(hi32(k.regs.v1[1]));
    const float a = f32(k.a), b = f32(k.b), c = f32(k.c), s11 = f32(k.s11);
    const float s9 = f32(k.regs.v9), s10 = f32(k.regs.v10);
    g.in(q0); g.in(q1); g.in(q2); g.in(q3);
    g.in(a); g.in(b); g.in(c); g.in(s11); g.in(s9); g.in(s10);
    const float p0 = g.mul(q0, a), p1 = g.mul(q1, b), p2 = g.mul(q2, c), p3 = g.mul(q3, 0.0f);
    const float t = g.add(g.add(p2, p0), g.add(p3, p1));
    float r = g.add(s11, t);
    r = g.add(s9, r);
    r = g.add(s10, r);
    if (!g.ok) return false;
    const float v = r > 0.0f ? 0.0f : r;
    uint32_t bits;
    std::memcpy(&bits, &v, 4);
    *out = bits;
    return true;
}

int fail(HlB2P10Stat *st, uint32_t why) {
    st->reason = why;
    return HLB2P10_DECLINE;
}

}  // namespace

extern "C" int hl_b2p10_scan(const HlB2P10Io *io, const HlB2P10In *in, HlB2P10Stat *st) {
    HlB2P10Stat zero{};
    *st = zero;
    const uint64_t ctx = in->self, sp = in->sp;
    const int64_t item = in->item, slot = in->slot;

    uint64_t rbase;
    if (!rd64(io, ctx + 0x38, &rbase)) return fail(st, 1);
    const uint64_t rec = rbase + (uint64_t)(item * 12);
    uint32_t first, end;
    if (!rd32(io, rec, &first) || !rd32(io, rec + 4, &end)) return fail(st, 1);
    if ((int32_t)first >= (int32_t)end) return HLB2P10_ANSWER;   /* nothing to walk: the guest returns with no effect */

    uint64_t tbase;
    if (!rd64(io, ctx + 0x20, &tbase)) return fail(st, 1);
    const uint64_t entries = tbase + (uint64_t)(item * 24);      /* x26: the entry holding the element table's pointer */

    /* ---- pass A: reads, the getter, the decisions ---- */
    static thread_local Candidate cands[kMaxCandidates];
    int n = 0;
    int64_t i = (int32_t)first;
    for (;;) {
        uint64_t elems;
        if (!rd64(io, entries, &elems)) return fail(st, 1);
        uint64_t obj;
        if (!rd64(io, elems + (uint64_t)(i * 8), &obj)) return fail(st, 1);
        if (obj) {
            uint8_t t, f;
            if (!rd(io, obj + 0x18, &t, 1)) return fail(st, 1);
            if (t == 1) {
                if (!rd(io, obj + 0x1a, &f, 1)) return fail(st, 1);
                if (!(f & 1)) {
                    uint64_t m1, m2;
                    if (!rd64(io, obj + 0x30, &m1)) return fail(st, 1);
                    if (m1 & in->mask_b) {
                        if (!rd64(io, obj + 0x38, &m2)) return fail(st, 1);
                        if (m2 & in->mask_a) {
                            if (io->getter(io->ctx, obj) == -1) {
                                if (n >= kMaxCandidates) return fail(st, 4);
                                Candidate &k = cands[n];
                                k.obj = obj;
                                if (!rd64(io, in->blk, &k.sstruct)) return fail(st, 1);
                                uint64_t cbv;
                                if (!rd64(io, ctx + 0x930, &cbv)) return fail(st, 1);
                                uint64_t pctx;
                                if (!rd64(io, ctx + 0x50, &pctx)) return fail(st, 1);
                                k.entry = pctx + (uint64_t)(slot * 24);
                                uint64_t qlist;   /* the guest loads the list pointer before the emit: it must be readable */
                                if (!rd64(io, k.entry, &qlist)) return fail(st, 1);
                                if (!rd(io, obj + 0xa0, k.regs.v1, 16)) return fail(st, 1);
                                uint32_t s10b;
                                if (!rd32(io, obj + 0x28, &s10b)) return fail(st, 1);
                                uint64_t p9;
                                if (!rd64(io, obj + 0x50, &p9)) return fail(st, 1);
                                uint32_t s9b = 0;   /* movi d9, #0 */
                                if (p9 && !rd32(io, p9, &s9b)) return fail(st, 1);
                                float fl[4];
                                if (!rd(io, k.sstruct + 0x60, fl, 16)) return fail(st, 1);
                                std::memcpy(&k.a, &fl[0], 4);
                                std::memcpy(&k.b, &fl[1], 4);
                                std::memcpy(&k.c, &fl[2], 4);
                                std::memcpy(&k.s11, &fl[3], 4);
                                k.cb = cbv;
                                k.blk8 = 0;
                                if (cbv) {
                                    if (!rd64(io, in->blk + 8, &k.blk8)) return fail(st, 1);
                                    if (!io->callable(io->ctx, cbv)) return fail(st, 2);
                                    st->virt_n++;
                                } else {
                                    st->inline_n++;
                                }
                                k.regs.v0 = k.c;
                                k.regs.v9 = s9b;
                                k.regs.v10 = s10b;
                                k.regs.v11 = k.s11;
                                k.score = 0;
                                if (!cbv && !dot_score(k, &k.score)) return fail(st, 3);
                                n++;
                                st->elements++;
                            }
                        }
                    }
                }
            }
        }
        ++i;
        uint32_t bound;
        if (!rd32(io, rec + 4, &bound)) return fail(st, 1);
        if (i >= (int64_t)(int32_t)bound) break;
    }

    /* ---- pass B: the effects, in the guest's order ---- */
    static const uint8_t zeros16[16] = {0};
    const uint32_t zero4 = 0;
    for (int k = 0; k < n; k++) {
        Candidate &cd = cands[k];
        if (!io->store(io->ctx, sp + 0x48, zeros16, 16)) return HLB2P10_LOST;
        uint64_t list;
        if (!rd64(io, cd.entry, &list)) return HLB2P10_LOST;
        io->emit(io->ctx, list, sp, &cd.regs);
        uint64_t list2, r;
        if (!rd64(io, cd.entry, &list2) || !rd64(io, list2 + 8, &r)) return HLB2P10_LOST;
        if (!io->store(io->ctx, r - 0x10, &cd.obj, 8)) return HLB2P10_LOST;
        if (cd.cb) {
            const uint64_t rec3[3] = {ctx, cd.sstruct, cd.blk8};
            if (!io->store(io->ctx, sp + 0x48, rec3, 24)) return HLB2P10_LOST;
            const uint32_t s0 = io->virt(io->ctx, cd.cb, cd.obj, sp, &cd.regs);
            if (!io->store(io->ctx, r - 8, &s0, 4)) return HLB2P10_LOST;
        } else {
            if (!io->store(io->ctx, r - 8, &cd.score, 4)) return HLB2P10_LOST;
        }
        if (!io->store(io->ctx, r - 4, &zero4, 4)) return HLB2P10_LOST;
    }
    return HLB2P10_ANSWER;
}
