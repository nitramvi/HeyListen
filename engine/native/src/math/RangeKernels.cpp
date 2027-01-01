// Copyright (C) 2026 Sacrappy
// Additional terms under GNU GPL v3 section 7(b): see ADDITIONAL-TERMS.md

// HeyListen native engine: the kernels of hl/math/RangeKernels.h, each float operation guarded by hl/math/Exact.h.
#include "hl/math/RangeKernels.h"

#include <cmath>
#include <cstring>

#include "hl/math/Exact.h"

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

namespace hl::math {

namespace {

constexpr int32_t kMaxCount = 1 << 16;   // items, and sub-records of one item
constexpr uint32_t kMaxName = 4096;      // a name longer than this declines
constexpr uint64_t kMaxSteps = 1u << 20; // item and sub-record visits per call (a bound on the loops)

uint32_t ld32(const uint8_t* b, int off) {
    uint32_t v;
    std::memcpy(&v, b + off, 4);
    return v;
}
uint64_t ld64(const uint8_t* b, int off) {
    uint64_t v;
    std::memcpy(&v, b + off, 8);
    return v;
}
float ldf(const uint8_t* b, int off) {
    float f;
    std::memcpy(&f, b + off, 4);
    return f;
}
void st32(uint8_t* p, uint32_t v) { std::memcpy(p, &v, 4); }
void st64(uint8_t* p, uint64_t v) { std::memcpy(p, &v, 8); }

bool rd(const HlB2P14Mem& m, uint64_t a, void* p, uint64_t n) { return m.read(m.ctx, a, p, n) != 0; }

// the length of the NUL-terminated string at a, read a byte at a time; false when it is not terminated within kMaxName bytes or a read fails
bool guest_strlen(const HlB2P14Mem& m, uint64_t a, uint64_t* len) {
    for (uint32_t i = 0; i < kMaxName; i++) {
        uint8_t c;
        if (!rd(m, a + i, &c, 1)) return false;
        if (c == 0) {
            *len = i;
            return true;
        }
    }
    return false;
}

}   // namespace

// ---- cursor_locate ----
// The table is sorted by key (non-decreasing). The answer is the interval [keys[p], keys[p + 1]) that holds the key's floor; the
// cursor keeps the previous answer, and when it is armed the answer is first looked for one step from it.
int cursor_locate(const uint8_t* t, uint32_t n, float key, const HlB2P14Cursor& in, HlB2P14Cursor& out) {
    if (n < 2) return kDeclined;
    Guard g;
    g.in(key);
    // the floor as an int32 without saturation (outside it the conversion sets flags and saturates)
    if (!g.ok || !(key >= -2147483648.0f && key < 2147483648.0f)) return kDeclined;
    const int64_t k = (int64_t)std::floor(key);
    const int64_t last = t[n - 1];

    // a key below zero (as the guest's unsigned compare reads it) or at or past the last key: the last key, and one more
    if (k < 0 || k >= last) {
        const float lf = (float)last;
        out.lo = bits(lf);
        out.hi = bits(lf + 1.0f);   // exact: a small integer and one
        out.index = (int32_t)(n - 1);
        out.armed = 0;
        return kAnswered;
    }

    // an armed cursor steps at most one interval: back when the key is below its first key, forward when it is above its first
    // key and the key is below the key after the next one (the test of the step's own interval is not made, as the guest does not)
    if (in.armed == 1) {
        const int64_t i = in.index;
        if (i < 0 || i >= (int64_t)n) return kDeclined;   // the guest would read outside the table
        if ((int64_t)t[i] >= k) {
            if (i >= 1 && (int64_t)t[i - 1] <= k) {
                out.lo = bits((float)t[i - 1]);
                out.hi = in.lo;
                out.index = (int32_t)(i - 1);
                out.armed = 0;
                return kAnswered;
            }
        } else if (i < (int64_t)n - 1 && (int64_t)t[i + 2] > k) {
            out.lo = in.hi;
            out.hi = bits((float)t[i + 2]);
            out.index = (int32_t)(i + 1);
            out.armed = 0;
            return kAnswered;
        }
    }

    // otherwise: a linear estimate of the position, then a walk to the interval. Below the first key the walk would leave the
    // table, so that case declines.
    if (k < t[0]) return kDeclined;
    const int64_t span = (int64_t)t[n - 1] - t[0];   // > 0: the last key is above the key
    const int64_t q = ((k - t[0]) * (int64_t)n) / span;   // 0 <= q < n
    int64_t p;
    if ((int64_t)t[q] <= k) {
        p = q;
        while ((int64_t)t[p + 1] <= k) ++p;   // ends: t[n - 1] is above the key
    } else {
        int64_t c = q;   // t[q] is above the key, so q >= 1 (t[0] is not)
        while ((int64_t)t[c - 1] > k) --c;   // ends: t[0] is not above the key
        p = c - 1;
    }
    out.lo = bits((float)t[p]);
    out.hi = bits((float)t[p + 1]);
    out.index = (int32_t)p;
    out.armed = 0;
    return kAnswered;
}

// ---- range_select ----
// Per item, the matching sub-records become records, in order, after the matches of the items before. A type 0 item tests its
// sub-records' single float against the parameter's three floats and two byte flags; a type 1 item tests a start and an end
// float as an interval against the parameter's first two floats, with its own flags. A match is stored only while the output
// capacity holds it; the result counts every match.
int range_select(const HlB2P14Mem& m, const HlB2P14Param& p, uint64_t items, int32_t count, int32_t stride, int32_t cap,
                 HlB2P14Out& out) {
    out.total = 0;
    out.emitted = 0;
    if (count < 1) return kAnswered;
    if (count > kMaxCount) return kDeclined;

    Guard g;
    int32_t total = 0;
    uint64_t steps = 0;
    for (int32_t j = 0; j < count; j++) {
        const uint64_t ia = items + (uint64_t)((int64_t)j * (int64_t)stride);
        uint8_t it[0x30];
        if (!rd(m, ia, it, sizeof it)) return kDeclined;
        const int32_t id = (int32_t)ld32(it, 0x2c), type = (int32_t)ld32(it, 0x28);
        if (p.id >= 0 && id != p.id) continue;
        if (type != 0 && type != 1) return kDeclined;   // the guest stops here (a fatal path)
        const bool t0 = type == 0;
        if (t0 ? p.b16 != 1 : p.b17 != 1) continue;
        const int32_t n = (int32_t)ld32(it, t0 ? 0x10 : 0x20);
        if (n < 1) continue;
        if (n > kMaxCount) return kDeclined;
        const uint64_t sub = ld64(it, t0 ? 0x08 : 0x18);
        const int32_t sstride = (int32_t)ld32(it, t0 ? 0x14 : 0x24);
        const int64_t room = (int64_t)cap - total;
        int64_t w22 = 0;
        for (int32_t k = 0; k < n; k++) {
            if (++steps > kMaxSteps) return kDeclined;
            const uint64_t sa = sub + (uint64_t)((int64_t)k * (int64_t)sstride);
            bool match;
            uint8_t flag_b = 1, flag_c = 1;   // the record's two flag bytes (+0x28, +0x29) for type 1 (type 0 writes 1, 1)
            if (t0) {
                uint8_t b[4];
                if (!rd(m, sa + 0x10, b, 4)) return kDeclined;
                const float v = g.in(ldf(b, 0));
                const bool eq2 = v == -2.0f, eq1 = v == -1.0f;
                const float e = v == -3.0f ? g.in(p.p8) : v;   // -3 selects the third parameter float instead
                const float p0 = g.in(p.p0), p4 = g.in(p.p4);
                const bool inside = !eq1 && !eq2 && p0 < e && e <= p4;
                match = (eq2 && (p.b15 & 1)) || (eq1 && (p.b14 & 1)) || inside || (p.b1a & 1);
            } else {
                uint8_t b[8];
                if (!rd(m, sa + 0x10, b, 8)) return kDeclined;
                const float start = g.in(ldf(b, 0)), end = g.in(ldf(b, 4));
                const float p0 = g.in(p.p0), p4 = g.in(p.p4);
                // the interval test: start at or below p4, and end at or above p4 (or end negative)
                const bool a_part = p.b18 == 1 && start <= p4 && (end < 0.0f || p4 <= end);
                // the flagged test: end not negative, flags clear, start above p0, end at or below p4
                const bool b_part = !(end < 0.0f) && !(p.b1a & 1) && (p.b19 & 1) && p0 < start && end <= p4;
                match = a_part || b_part || p.b1a != 0;
                flag_b = b_part ? 1 : 0;
                flag_c = ((p0 < start) || (p.b14 & 1)) ? 1 : 0;
            }
            if (!match) continue;   // (the guest's running count w22 counts MATCHES only: a record's place is total + the matches before it)
            if (w22 < room) {
                if (out.emitted >= HL_B2P14_EMIT_MAX) return kDeclined;
                const uint64_t name = ld64(it, 0);
                uint64_t len = 0;
                if (name != 0 && !guest_strlen(m, name, &len)) return kDeclined;
                HlB2P14Emit& em = out.emit[out.emitted++];
                em.index = (uint32_t)(total + w22);
                uint8_t* r = em.rec;
                std::memset(r, 0, HL_B2P14_REC);
                st64(r + 0x00, ia);
                st64(r + 0x08, name);
                st64(r + 0x10, len);
                st64(r + 0x18, sa);
                st32(r + 0x20, t0 ? 0u : 1u);
                st32(r + 0x24, (uint32_t)id);
                r[0x28] = t0 ? 1 : flag_b;
                r[0x29] = t0 ? 1 : flag_c;
            }
            ++w22;
        }
        total += (int32_t)w22;
    }
    if (!g.ok) return kDeclined;
    out.total = (uint32_t)total;
    return kAnswered;
}

}   // namespace hl::math
