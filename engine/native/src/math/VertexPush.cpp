// Copyright (C) 2026 Sacrappy

// HeyListen native engine: the vertex transform and push-out of 0x81b409e0 (hl/math/VertexPush.h). Our own formulation: the guest's operations in its order
// (no fused forms here: every product and sum is rounded alone), over the exact rules of hl/math/ArmOps.h (Fast; there is no fused sum, so Total would
// answer nothing more). Checked against the game's own function by tests/test_push_oracle.py.
#include "hl/math/VertexPush.h"

#include <array>
#include <cmath>
#include <cstring>
#include <map>

#include "hl/math/ArmOps.h"

namespace hl::math {

namespace {

using namespace armops;

constexpr uint64_t kCellBlock = 0x84ca4680ULL;   // pointer to the constants record
constexpr uint64_t kCellFlag = 0x84cb83b0ULL;    // pointer to a profiler enable byte

struct Span {
    uint64_t lo = ~0ull, hi = 0;
    void add(uint64_t a, uint64_t n) { if (a < lo) lo = a; if (a + n > hi) hi = a + n; }
    bool empty() const { return lo >= hi; }
    bool meets(const Span& o) const { return !empty() && !o.empty() && lo < o.hi && o.lo < hi; }
};

struct Reader {
    const VpMem& m;
    bool bad = false;
    template <class T> T get(uint64_t a) {
        T v{};
        if (!m.read(m.ctx, a, &v, sizeof v)) { bad = true; std::memset(&v, 0, sizeof v); }
        return v;
    }
    float f(uint64_t a) { return f32(get<uint32_t>(a)); }
};

}   // namespace

int vertex_push(const VpMem& mem, const VpArgs& a, VpOut& out) {
    out.nstores = 0; out.fpsr_add = 0; out.set_x0 = 0; out.x0val = 0;
    std::memset(out.path, 0, sizeof out.path);
    Reader rd{mem};
    const uint32_t mode = rd.get<uint32_t>(a.x3 + 0x40);
    if (rd.bad) return VP_READ;
    if (mode == 0) return VP_ANSWERED;   // returns at once
    const float s8 = f32(a.s0);
    if (!(s8 > 0.0f) && !std::isnan(s8) && (mode & ~1u) == 2) return VP_ANSWERED;   // s0 <= 0 and mode 2 or 3: returns at once

    // the profiler scope: only the thread record present with no profiler state is answered (no call at all)
    const uint64_t slot = rd.get<uint64_t>(a.tpidr + 0x20);
    if (rd.bad) return VP_READ;
    if (slot == 0) return VP_PROFILER;
    const uint64_t prof = rd.get<uint64_t>(slot + 0x3e0);
    const uint64_t flagp = rd.get<uint64_t>(kCellFlag);
    (void)rd.get<uint8_t>(flagp);
    if (rd.bad) return VP_READ;
    if (prof != 0) return VP_PROFILER;
    out.set_x0 = 1; out.x0val = slot;

    Ops<Fast> o;
    const float s0m = rd.f(a.x3 + 0x28);
    const uint32_t cnt = rd.get<uint32_t>(a.x0 + 0x30);
    const uint64_t cp = rd.get<uint64_t>(kCellBlock);
    float q1[4];
    for (int i = 0; i < 4; i++) q1[i] = rd.f(cp + 0x60 + 4 * i);
    if (rd.bad) return VP_READ;
    // v2.2s = q1.2s / v8.2s, v8 = {s0, 0}: lane 0 is the scale; lane 1 is q1[1] / 0, which only raises a flag
    const float s2 = o.div(o.in(q1[0]), o.in(s8));
    // lane 1 is q1[1] / 0 and is never used, but it is computed: 0 / 0 raises the invalid-operation flag. A non-zero numerator would raise division-by-zero on
    // the hardware; the translation (which the replay compares, and the lifted oracle) raises nothing for it, so neither does this.
    if (is_zero(q1[1])) out.fpsr_add |= 0x01;
    else if (!ordinary(q1[1])) return VP_VALUE;
    if (!o.ok()) return VP_VALUE;
    const bool m1 = mode == 1, m2 = mode == 2, m3 = mode == 3;
    if (!(m1 || m2 || m3) || (int32_t)cnt < 1) return VP_ANSWERED;   // nothing else happens (the exit scope returns)
    if (cnt > kVpMaxEntries) return VP_BIG;

    // the loop's loop-invariant reads
    const uint64_t entries = rd.get<uint64_t>(a.x0 + 0x28);
    const uint64_t srcbase = rd.get<uint64_t>(a.x2 + 0x18);
    const uint32_t stride = rd.get<uint8_t>(a.x2 + 0x24);
    const uint64_t vecout = rd.get<uint64_t>(a.x1 + 0x20);
    const uint64_t fltout = m2 ? rd.get<uint64_t>(a.x3 + 0x18) : 0;
    float M[4][4];   // rows m0, m1, m2 and the translation, at +0x90, +0xa0, +0xb0, +0xc0
    for (int r = 0; r < 4; r++) for (int l = 0; l < 4; l++) M[r][l] = o.in(rd.f(a.x2 + 0x90 + 16 * r + 4 * l));
    float lim = 0, s4 = 0, s5 = 0;
    if (m2 || m3) {
        lim = o.in(rd.f(a.x0 + (m3 ? 0x40 : 0x38)));
        s4 = o.in(rd.f(cp + 0x50));
        s5 = o.div(q1[0], lim);
        if (m2) s5 = o.mul(s5, s2);   // mode 2: s5 = (q1[0] / lim) * s2, s2 itself stays
    }
    const float s0 = o.in(s0m);
    if (rd.bad) return VP_READ;
    if (!o.ok()) return VP_VALUE;
    const float s2x = m3 ? o.mul(s5, s2) : s2;   // mode 3: s2 = (q1[0] / lim) * s2 is the scale used per entry
    if (!o.ok()) return VP_VALUE;

    std::map<uint64_t, std::array<uint8_t, 16>> vo;   // the output vectors written (final values)
    std::map<uint64_t, uint32_t> fo;                  // the distances written
    Span sEntries, sSrc, sBlock, sCells, sVec, sFlt;
    sEntries.add(entries, 16ull * cnt);
    sBlock.add(a.x2 + 0x90, 0x40);
    sCells.add(a.x0 + 0x28, 0x18); sCells.add(a.x2 + 0x18, 8); sCells.add(a.x2 + 0x24, 1); sCells.add(a.x1 + 0x20, 8);
    sCells.add(a.x3 + 0x18, 0x30); sCells.add(cp + 0x50, 0x20);
    (void)sBlock;

    auto readvec = [&](uint64_t addr, float v[4]) {
        const auto it = vo.find(addr);
        if (it != vo.end()) { std::memcpy(v, it->second.data(), 16); return; }
        for (int l = 0; l < 4; l++) v[l] = rd.f(addr + 4 * l);
    };
    auto putvec = [&](uint64_t addr, const float v[4]) {
        std::array<uint8_t, 16> b;
        std::memcpy(b.data(), v, 16);
        vo[addr] = b;
    };

    for (uint32_t i = 0; i < cnt; i++) {
        const uint64_t e = entries + 16ull * i;
        const uint32_t oidx = rd.get<uint16_t>(e);
        const uint32_t sidx = rd.get<uint16_t>(e + 2);
        const uint64_t sa = srcbase + (uint64_t)stride * sidx;
        float src[3];
        for (int l = 0; l < 3; l++) src[l] = o.in(rd.f(sa + 4 * l));
        sSrc.add(sa, 16);
        if (rd.bad) return VP_READ;
        // pos = ((T + M0 * x) + M1 * y) + M2 * z, lane by lane
        float pos[4];
        for (int l = 0; l < 4; l++) {
            float t = o.add(M[3][l], o.mul(M[0][l], src[0]));
            t = o.add(t, o.mul(M[1][l], src[1]));
            pos[l] = o.add(t, o.mul(M[2][l], src[2]));
        }
        if (!o.ok()) return VP_VALUE;
        const uint64_t oa = vecout + 16ull * oidx;
        sVec.add(oa, 16);
        if (m1) {
            putvec(oa, pos);
            out.path[0]++;
            continue;
        }
        if (m3) {
            const float d = o.in(rd.f(e + 8));
            const float s7 = o.sub(s0, d);
            if (!o.ok()) return VP_VALUE;
            if (s7 <= s4) { putvec(oa, pos); out.path[1]++; continue; }
            if (s7 >= lim) { out.path[2]++; break; }   // the loop ends
            float cur[4], diff[4], sq[3];
            readvec(oa, cur);
            if (rd.bad) return VP_READ;
            for (int l = 0; l < 4; l++) diff[l] = o.sub(o.in(cur[l]), pos[l]);
            for (int l = 0; l < 3; l++) sq[l] = o.mul(diff[l], diff[l]);
            const float dist = o.sqrt(o.add(o.add(sq[0], sq[1]), sq[2]));
            const float k = o.in(rd.f(e + 0xc));
            float s7b = o.mul(s7, k);
            s7b = o.mul(s2x, s7b);
            if (!o.ok()) return VP_VALUE;
            if (dist <= s7b) { out.path[4]++; continue; }
            const float g0 = o.div(q1[0], dist), g1 = o.div(q1[1], o.in(dist));
            const float h = o.sub(s7b, dist);
            const float ab[2] = {o.mul(g0, h), o.mul(g1, h)};
            float res[4];
            for (int l = 0; l < 4; l++) res[l] = o.add(cur[l], o.mul(diff[l], ab[l & 1]));
            if (!o.ok()) return VP_VALUE;
            putvec(oa, res);
            out.path[3]++;
            continue;
        }
        // mode 2
        float cur[4], diff[4], sq[3];
        readvec(oa, cur);
        if (rd.bad) return VP_READ;
        for (int l = 0; l < 4; l++) diff[l] = o.sub(o.in(cur[l]), pos[l]);
        for (int l = 0; l < 3; l++) sq[l] = o.mul(diff[l], diff[l]);
        const float dist = o.sqrt(o.add(o.add(sq[0], sq[1]), sq[2]));
        const float d = o.in(rd.f(e + 4));
        float s18 = o.sub(s0, d);
        if (!o.ok()) return VP_VALUE;
        const uint64_t fa = fltout + 4ull * oidx;
        sFlt.add(fa, 4);
        if (s18 <= s4) {
            fo[fa] = bits(dist);
            out.path[5]++;
            continue;
        }
        if (s18 >= lim) { putvec(oa, pos); out.path[6]++; continue; }
        s18 = o.mul(s5, s18);
        s18 = o.sub(s2, s18);
        float s17;
        {
            const auto it = fo.find(fa);
            s17 = it != fo.end() ? f32(it->second) : rd.f(fa);
            if (rd.bad) return VP_READ;
            s17 = o.mul(s18, o.in(s17));
        }
        if (!o.ok()) return VP_VALUE;
        if (dist <= s17) { out.path[8]++; continue; }
        const float g0 = o.div(q1[0], dist), g1 = o.div(q1[1], o.in(dist));
        const float h = o.sub(s17, dist);
        const float ab[2] = {o.mul(g0, h), o.mul(g1, h)};
        float res[4];
        for (int l = 0; l < 4; l++) res[l] = o.add(cur[l], o.mul(diff[l], ab[l & 1]));
        if (!o.ok()) return VP_VALUE;
        putvec(oa, res);
        out.path[7]++;
    }
    if (!o.ok()) return VP_VALUE;

    // reads that the guest makes after its stores must not see them
    if (!vo.empty()) {
        if (sVec.meets(sEntries) || sVec.meets(sSrc) || sVec.meets(sBlock) || sVec.meets(sCells) || sVec.meets(sFlt)) return VP_OVERLAP;
        for (const auto& kv : vo) if (kv.first + 16 > a.sp - 0x100 && kv.first < a.sp) return VP_OVERLAP;
    }
    if (!fo.empty()) {
        if (sFlt.meets(sEntries) || sFlt.meets(sSrc) || sFlt.meets(sBlock) || sFlt.meets(sCells) || sFlt.meets(sVec)) return VP_OVERLAP;
        for (const auto& kv : fo) if (kv.first + 4 > a.sp - 0x100 && kv.first < a.sp) return VP_OVERLAP;
    }
    if (rd.bad) return VP_READ;
    for (const auto& kv : vo) {
        VpStore& s = out.stores[out.nstores++];
        s.addr = kv.first; s.len = 16; std::memcpy(s.bytes, kv.second.data(), 16);
    }
    for (const auto& kv : fo) {
        VpStore& s = out.stores[out.nstores++];
        s.addr = kv.first; s.len = 4; std::memcpy(s.bytes, &kv.second, 4);
    }
    return VP_ANSWERED;
}

}   // namespace hl::math
