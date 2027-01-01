// Copyright (C) 2026 Sacrappy

// HeyListen native engine: the bind-pose builder (hl/math/PoseBind.h). Written from the behaviour of the guest function: our own
// structure (a reader with an overlap check, a quaternion extractor, a plan of stores), the guest's float operations in the guest's
// order, each through the Guard of hl/math/Exact.h (a value the translation and x86 could tell differently declines the call).
#include "hl/math/PoseBind.h"

#include <cstring>

#include "hl/math/Exact.h"

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

namespace hl::math {

namespace {

struct Span { uint64_t lo = ~0ull, hi = 0; bool hit(uint64_t a, uint32_t n) const { return a < hi && a + n > lo; } void add(uint64_t a, uint32_t n) { if (a < lo) lo = a; if (a + n > hi) hi = a + n; } };

struct Mem {
    const uint8_t* base = nullptr;
    Span planned[2];    // hulls of the bytes the planned stores cover: [0] the records, [1] the mark bytes
    bool bad = false;   // a read that must decline
    const uint8_t* at(uint64_t a, uint32_t n) {
        if (a < 0x10000 || planned[0].hit(a, n) || planned[1].hit(a, n)) { bad = true; static const uint8_t zero[16] = {}; return zero; }
        return base + a;
    }
    template <class T> T get(uint64_t a) { T v; std::memcpy(&v, at(a, sizeof(T)), sizeof(T)); return v; }
    float f(uint64_t a) { return get<float>(a); }
};

// w + a*b rounded once (Guard::fma), except that an exact cancellation to zero is a legitimate zero (the identity rotation gives
// one: the sum of a product and its negation is +0 on both sides, FZ or not)
float fused(Guard& g, float w, float a, float b) {
    const double p = (double)a * (double)b, s = p + (double)w;
    if (s == 0.0) return (float)s;
    return g.fma(w, a, b);
}

struct Pose { float q[4]; float t[3]; };   // quaternion x y z w, translation

// The rotation (rows a, b, c: row i = the i-th stored row's first three floats) to a quaternion, and the translation row d.
// Returns false (Guard failed) when a value is outside the exact rules.
bool extract(Guard& g, const float a[3], const float b[3], const float c[3], const float d[3], Pose& out) {
    for (int i = 0; i < 3; i++) { g.in(a[i]); g.in(b[i]); g.in(c[i]); g.in(d[i]); }
    if (!g.ok) return false;
    const float e_ba = g.add(b[1], a[0]), e_cb = g.add(c[2], b[1]), e_ca = g.add(c[2], a[0]);
    float w2 = g.add(c[2], e_ba);
    w2 = g.add(w2, 1.0f);
    w2 = g.mul(w2, 0.25f);
    const float x2 = fused(g, w2, e_cb, -0.5f), y2 = fused(g, w2, e_ca, -0.5f), z2 = fused(g, w2, e_ba, -0.5f);
    if (!g.ok) return false;
    int which;   // 0 w, 1 x, 2 y, 3 z: the largest of the four squares, ties going to the later test as the guest's chain does
    if (w2 > x2) {
        if (w2 > y2) which = (w2 > z2) ? 0 : 3;
        else which = (y2 > z2) ? 2 : 3;
    } else {
        if (x2 > y2) which = (x2 > z2) ? 1 : 3;
        else which = (y2 > z2) ? 2 : 3;
    }
    const float big2 = which == 0 ? w2 : which == 1 ? x2 : which == 2 ? y2 : z2;
    const float v = g.sqrt(big2);
    if (!g.ok) return false;
    const float r = g.div(0.25f, v);
    if (!g.ok) return false;
    float q[4];
    switch (which) {
    case 0:
        q[0] = g.mul(r, g.sub(b[2], c[1]));
        q[1] = g.mul(r, g.sub(c[0], a[2]));
        q[2] = g.mul(r, g.sub(a[1], b[0]));
        q[3] = v;
        break;
    case 1:
        q[0] = v;
        q[1] = g.mul(r, g.add(b[0], a[1]));
        q[2] = g.mul(r, g.add(c[0], a[2]));
        q[3] = g.mul(r, g.sub(b[2], c[1]));
        break;
    case 2:
        q[0] = g.mul(r, g.add(a[1], b[0]));
        q[1] = v;
        q[2] = g.mul(r, g.add(c[1], b[2]));
        q[3] = g.mul(r, g.sub(c[0], a[2]));
        break;
    default:
        q[0] = g.mul(r, g.add(a[2], c[0]));
        q[1] = g.mul(r, g.add(b[2], c[1]));
        q[2] = v;
        q[3] = g.mul(r, g.sub(a[1], b[0]));
        break;
    }
    if (!g.ok) return false;
    std::memcpy(out.q, q, sizeof q);
    // the translation row: the matrix is stored transposed, so d's lanes are the fourth column of the three rows
    out.t[0] = d[0]; out.t[1] = d[1]; out.t[2] = d[2];
    return true;
}

}   // namespace

int pose_bind_plan(const PoseBindArgs& a, uint32_t* n_stores) {
    Mem m;
    m.base = a.mem;
    Guard g;
    uint32_t ns = 0;
    const uint64_t owner = a.owner;
    const uint64_t skel = m.get<uint64_t>(owner + 8);
    const int32_t n = m.get<int32_t>(skel + 8);
    if (m.bad) return kPoseBindMemory;
    if (n >= 1) {
        if (a.cap < 1 || (uint32_t)n > (a.cap - 1) / 2) return kPoseBindSize;
        const uint64_t want[3] = {m.get<uint64_t>(a.cell[0]), m.get<uint64_t>(a.cell[1]), m.get<uint64_t>(a.cell[2])};
        for (uint32_t i = 0; i < (uint32_t)n; i++) {
            const uint32_t rec_count = m.get<uint32_t>(owner + 0x20);
            const uint64_t recs_base = m.get<uint64_t>(owner + 0x28);
            const uint32_t rec_slot = i < rec_count ? i : 0;
            const uint64_t skel2 = m.get<uint64_t>(owner + 8);
            const uint32_t refs_n = m.get<uint32_t>(skel2 + 8);
            const uint64_t refs = m.get<uint64_t>(skel2 + 0x10);
            const uint64_t ref = refs + (refs_n > i ? i : 0) * 4ull;
            const int64_t group = m.get<int16_t>(ref), slot = m.get<int16_t>(ref + 2);
            const uint64_t groups = m.get<uint64_t>(m.get<uint64_t>(skel2 + 0x28) + 0x28);
            const uint64_t model = m.get<uint64_t>(m.get<uint64_t>(groups + (uint64_t)group * 8));
            const uint64_t vt = m.get<uint64_t>(model);
            if (m.bad) return kPoseBindMemory;
            if (m.get<uint64_t>(vt + 0xa0) != want[0] || m.get<uint64_t>(vt + 0x68) != want[1]) return kPoseBindVirtual;
            const uint64_t shared = m.get<uint64_t>(model + 0xf8);
            const uint64_t info = m.get<uint64_t>(m.get<uint64_t>(shared) + 0x10);
            const uint32_t parent = m.get<uint16_t>(info + (uint64_t)(slot * 0x58) + 0x22);
            const uint64_t pool = m.get<uint64_t>(shared + 0x18);
            const uint64_t mat = pool + (uint64_t)(slot * 0x60);
            float row[4][3];
            for (int r = 0; r < 4; r++) for (int k = 0; k < 3; k++) row[r][k] = m.f(mat + 0x20 + r * 0x10 + k * 4);
            if (m.bad) return kPoseBindMemory;
            Pose p;
            if (!extract(g, row[0], row[1], row[2], row[3], p)) return kPoseBindValue;
            // the parent's scale applies unless this bone is hidden
            const uint32_t hide_n = m.get<uint32_t>(skel2 + 0x18);
            const uint64_t hide = m.get<uint64_t>(skel2 + 0x20);
            const uint16_t hide_word = m.get<uint16_t>(hide + (hide_n > i ? i : 0) * 4ull + 2);
            if (m.bad) return kPoseBindMemory;
            if (!(hide_word & 1)) {
                if (m.get<uint64_t>(vt + 0x30) != want[2]) return kPoseBindVirtual;
                const uint32_t parent_count = m.get<uint16_t>(m.get<uint64_t>(shared) + 0x38);
                if ((int32_t)parent < (int32_t)parent_count) {
                    const uint64_t sc = pool + (uint64_t)parent * 0x60 + 0x10;
                    const float s[3] = {m.f(sc), m.f(sc + 4), m.f(sc + 8)};
                    if (m.bad) return kPoseBindMemory;
                    for (int k = 0; k < 3; k++) { g.in(s[k]); p.t[k] = g.mul(p.t[k], s[k]); }
                    if (!g.ok) return kPoseBindValue;
                }
            }
            if (m.bad) return kPoseBindMemory;
            // the stores: the 28-byte record, then the mark byte
            PoseBindStore& st = a.stores[ns++];
            st.addr = recs_base + (uint64_t)rec_slot * 0x1c;
            st.len = 28;
            std::memcpy(st.data, p.q, 16);
            std::memcpy(st.data + 16, p.t, 12);
            m.planned[0].add(st.addr, 28);
            // (in the guest the two reads below follow the record's store: they must not overlap it)
            const uint32_t flag_count = m.get<uint32_t>(owner + 0x60);
            const uint64_t flag_base = m.get<uint64_t>(owner + 0x68);
            if (m.bad) return kPoseBindMemory;
            PoseBindStore& fl = a.stores[ns++];
            fl.addr = flag_base + (i < flag_count ? i : 0);
            fl.len = 1;
            fl.data[0] = 2;
            m.planned[1].add(fl.addr, 1);
        }
    }
    PoseBindStore& last = a.stores[ns++];
    last.addr = owner + 0x70;
    last.len = 1;
    last.data[0] = 0;
    if (m.bad) return kPoseBindMemory;
    *n_stores = ns;
    return kPoseBindOk;
}

}   // namespace hl::math
