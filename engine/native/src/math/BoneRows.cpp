// Copyright (C) 2026 Sacrappy

// HeyListen native engine: the bone-row loop of hl/math/BoneRows.h, each float operation guarded by hl/math/Exact.h.
//
// Per index i (record R_i at recs + 96 i: flags F at +0, V_i at +0x10, the block L_i = rows at +0x20..+0x5f; K = the 16-bit key at
// table + 88 i + 34; M = the matrix at mats + 64 K, rows M0..M3; W = the flags word of record K, read only when F has bit 23):
//   scale    = F bit 23 and W lacks bit 24 or 25.            V = V_K; a, b, c = 1 / V[0..2]; S_j = M_j * (a, b, c) for j < 3; S_3 = M_3
//     F has bits 26 and 27: O = (S_0, S_1, S_2, S_3)
//     else:                  O_k = sum_{j<3} S_j L_k[j] (k < 3), O_3 = sum_{j<3} S_j (L_3[j] V_K[j]) + S_3
//   else F lacks bit 26 or 27: O_k = sum_{j<3} M_j L_k[j] (k < 3), O_3 = sum_{j<3} M_j L_3[j] + M_3
//   else:                  O = M (a copy)
//   F lacks bit 24 or 25:  O rows k < 3 are multiplied lane-wise by V_i[k]
// The sums are fused: the first product rounded, then each further term as one fused multiply-add (the guest's FMLA chain).
// The guest reads and writes in index order: M may be an earlier O (index K < i), taken from the call's own output; a read of the
// records or the table that falls on the output range declines (the guest's stores would change what it reads).
#include "hl/math/BoneRows.h"

#include <cstring>

#include "hl/math/Exact.h"

namespace hl::math {

namespace {

constexpr int kAnswered = 1;
constexpr int kDeclined = 0;

struct Row {
    float v[4];
};

struct Access {
    const BoneMem& mem;
    uint64_t ostart, oend;   // the output range: the guest's writes; records and keys must not lie on it

    bool plain(uint64_t a, void* p, uint64_t n) const {
        if (a < oend && ostart < a + n) return false;
        return mem.read(mem.ctx, a, p, n) != 0;
    }
};

Row load_row(const uint8_t* p) {
    Row r;
    std::memcpy(r.v, p, 16);
    return r;
}

// the sum of the three products with the scalars L[0..2] and the lanes X0..X2: the first rounded, the rest fused (FMLA chain)
Row combine(Guard& g, const Row& x0, const Row& x1, const Row& x2, const float L[3]) {
    Row r;
    for (int l = 0; l < 4; l++) {
        float acc = g.mul(x0.v[l], L[0]);
        acc = g.fma(acc, x1.v[l], L[1]);
        acc = g.fma(acc, x2.v[l], L[2]);
        r.v[l] = acc;
    }
    return r;
}

}  // namespace

int bone_rows(const BoneMem& mem, uint64_t recs, uint64_t mats, uint64_t table, int32_t first, int32_t last, uint8_t* out, uint32_t cap) {
    if (last <= first) return kAnswered;
    const int64_t count = (int64_t)last - (int64_t)first;
    if ((uint64_t)count * 64 > cap) return kDeclined;
    Access acc{mem, mats + (uint64_t)(int64_t)first * 64, mats + (uint64_t)(int64_t)last * 64};
    Guard g;

    for (int64_t i = first; i < last; i++) {
        uint8_t kb[2];
        if (!acc.plain((uint64_t)((int64_t)table + 88 * i + 34), kb, 2)) return kDeclined;
        const uint32_t K = (uint32_t)kb[0] | ((uint32_t)kb[1] << 8);
        const uint64_t ri = (uint64_t)((int64_t)recs + 96 * i);
        const uint64_t rk = (uint64_t)((int64_t)recs + 96 * (int64_t)K);
        uint32_t F, W = 0;
        if (!acc.plain(ri, &F, 4)) return kDeclined;
        if ((F & 0x800000u) && !acc.plain(rk, &W, 4)) return kDeclined;

        // M_K: an earlier output of this call when K is an index already written, else the guest's memory (not yet written)
        uint8_t mbytes[64];
        if ((int64_t)K >= first && (int64_t)K < i) {
            std::memcpy(mbytes, out + 64 * ((int64_t)K - first), 64);
        } else if (!mem.read(mem.ctx, mats + 64ull * K, mbytes, 64)) {
            return kDeclined;
        }
        const Row M0 = load_row(mbytes), M1 = load_row(mbytes + 16), M2 = load_row(mbytes + 32), M3 = load_row(mbytes + 48);

        // every operand the guest's vector ops read is checked in full (all lanes): a subnormal lane is an input flag under FZ, and
        // the guest runs the unused lanes too; a copy-only path moves M3 as bits and checks nothing
        const bool scale = (F & 0x800000u) && (0x3000000u & ~W) != 0;
        const bool tail = (0x3000000u & ~F) != 0;
        Row O[4];
        if (scale) {
            uint8_t vb[16];
            if (!acc.plain(rk + 0x10, vb, 16)) return kDeclined;
            const Row V = load_row(vb);
            for (int l = 0; l < 3; l++) g.in(V.v[l]);
            const float a = g.div(1.0f, V.v[0]), b = g.div(1.0f, V.v[1]), c = g.div(1.0f, V.v[2]);
            const float sc[3] = {a, b, c};
            const Row Mj[3] = {M0, M1, M2};
            Row S[3];
            for (int j = 0; j < 3; j++)
                for (int l = 0; l < 4; l++) S[j].v[l] = g.mul(g.in(Mj[j].v[l]), sc[j]);
            if ((0xc000000u & ~F) != 0) {
                uint8_t lb[64];
                if (!acc.plain(ri + 0x20, lb, 64)) return kDeclined;
                const Row L0 = load_row(lb), L1 = load_row(lb + 16), L2 = load_row(lb + 32), L3 = load_row(lb + 48);
                const float l0[3] = {g.in(L0.v[0]), g.in(L0.v[1]), g.in(L0.v[2])};
                const float l1[3] = {g.in(L1.v[0]), g.in(L1.v[1]), g.in(L1.v[2])};
                const float l2[3] = {g.in(L2.v[0]), g.in(L2.v[1]), g.in(L2.v[2])};
                // the guest scales all four lanes of L3 by V (lanes 0..2 of the product are the scalars below)
                float l3s[4];
                for (int j = 0; j < 4; j++) l3s[j] = g.mul(g.in(L3.v[j]), g.in(V.v[j]));
                const float l3[3] = {l3s[0], l3s[1], l3s[2]};
                O[0] = combine(g, S[0], S[1], S[2], l0);
                O[1] = combine(g, S[0], S[1], S[2], l1);
                O[2] = combine(g, S[0], S[1], S[2], l2);
                const Row t = combine(g, S[0], S[1], S[2], l3);
                for (int l = 0; l < 4; l++) O[3].v[l] = g.add(t.v[l], g.in(M3.v[l]));
            } else {
                for (int j = 0; j < 3; j++) O[j] = S[j];
                O[3] = M3;   // a move: M3 is not checked
            }
        } else if ((0xc000000u & ~F) != 0) {
            uint8_t lb[64];
            if (!acc.plain(ri + 0x20, lb, 64)) return kDeclined;
            const Row L0 = load_row(lb), L1 = load_row(lb + 16), L2 = load_row(lb + 32), L3 = load_row(lb + 48);
            const Row Mx[3] = {M0, M1, M2};
            Row X[3];
            for (int j = 0; j < 3; j++)
                for (int l = 0; l < 4; l++) X[j].v[l] = g.in(Mx[j].v[l]);
            const float l0[3] = {g.in(L0.v[0]), g.in(L0.v[1]), g.in(L0.v[2])};
            const float l1[3] = {g.in(L1.v[0]), g.in(L1.v[1]), g.in(L1.v[2])};
            const float l2[3] = {g.in(L2.v[0]), g.in(L2.v[1]), g.in(L2.v[2])};
            const float l3[3] = {g.in(L3.v[0]), g.in(L3.v[1]), g.in(L3.v[2])};
            O[0] = combine(g, X[0], X[1], X[2], l0);
            O[1] = combine(g, X[0], X[1], X[2], l1);
            O[2] = combine(g, X[0], X[1], X[2], l2);
            const Row t = combine(g, X[0], X[1], X[2], l3);
            for (int l = 0; l < 4; l++) O[3].v[l] = g.add(t.v[l], g.in(M3.v[l]));
        } else {
            O[0] = M0;
            O[1] = M1;
            O[2] = M2;
            O[3] = M3;   // a move: not checked
        }

        if (tail) {
            uint8_t vb[16];
            if (!acc.plain(ri + 0x10, vb, 16)) return kDeclined;
            const Row Vi = load_row(vb);
            for (int k = 0; k < 3; k++) g.in(Vi.v[k]);
            for (int k = 0; k < 3; k++)
                for (int l = 0; l < 4; l++) O[k].v[l] = g.mul(g.in(O[k].v[l]), Vi.v[k]);
        }
        if (!g.ok) return kDeclined;
        std::memcpy(out + 64 * (i - first), O, 64);
    }
    return g.ok ? kAnswered : kDeclined;
}

}  // namespace hl::math
