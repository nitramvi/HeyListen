// Copyright (C) 2026 Sacrappy

// HeyListen native engine: the call-free path of the object state step of 0x80833760 (hl/app/ObjStateStep.h). Our own formulation of the step's logic (the
// order of reads and writes is kept where one can alias the other: the kernel's overlay answers reads from its own earlier writes). Checked against the game's
// own function by tests/test_state_oracle.py.
#include "hl/app/ObjStateStep.h"
#include "hl/app/Overlay.h"

#include <bit>
#include <cstring>

namespace hl::app {

namespace {

constexpr uint64_t kRngCell = 0x84c9df08ULL;   // 0x84c9d000 + 0xf08: a pointer to a pointer to the generator's four words

using Memory = Overlay;

// a child record whose flag word has bit 9 clear gets bits 8 and 9 cleared and a reset float at +0xbc
void reset_child(Memory& m, uint64_t child) {
    const uint32_t w = m.rd<uint32_t>(child + 0xa0);
    if (w & 0x200u) return;
    m.wr<uint32_t>(child + 0xa0, w & 0xfffffcffu);
    m.wr<uint32_t>(child + 0xbc, 0xbf800000u);   // -1.0f
}

}   // namespace

int obj_state_step(const OsMem& mem, const OsArgs& a, OsOut& out) {
    out.nruns = 0; out.set_x0 = 0; out.x0val = 0; out.stage = 0;
    Memory m(mem.read, mem.ctx, a.sp);
    const uint64_t obj = a.obj;
    const uint32_t f = a.flags & 0xffu;
    auto fin = [&](int rc) {
        if (rc != OS_ANSWERED) return rc;
        if (m.frame) return (int)OS_OVERLAP;
        if (m.bad) return (int)OS_READ;
        return m.runs(out.runs, out.nruns, kOsMaxRuns) ? (int)OS_ANSWERED : (int)OS_BIG;
    };
    auto early = [&](int rc) { return m.frame ? (int)OS_OVERLAP : m.bad ? (int)OS_READ : rc; };

    // (1) the owner record's minimum: raised to the state table's entry for the current state
    if (const uint64_t owner = m.rd<uint64_t>(obj + 0xa8)) {
        const int32_t state = m.rd<int32_t>(obj + 0xf4);
        const int32_t want = m.rd<int32_t>(obj + (int64_t)state * 16 + 0x1a8);
        const int32_t cur = m.rd<int32_t>(owner + 0x2c);
        if (!(cur >= want)) m.wr<int32_t>(owner + 0x2c, want);
    }
    if (!m.ok()) return early(OS_READ);
    // (2) a record whose byte +0xc9 is not negative runs only when its first present link is set
    const int8_t gate = m.rd<int8_t>(obj + 0xc9);
    if (gate >= 0) {
        const uint64_t p = m.rd<uint64_t>(obj + 0x48);
        const int8_t sel = m.rd<int8_t>(p + 0x95);
        if (!m.ok()) return early(OS_READ);
        if (sel < 0) return fin(OS_ANSWERED);
        const uint64_t link = m.rd<uint64_t>(p + 8 + 8 * (uint64_t)(sel < 4 ? sel : 0));
        if (!m.ok()) return early(OS_READ);
        if (link == 0) return fin(OS_ANSWERED);
    }
    // (3) the state machine: [+0xf4] is the state, [+0xf8] the next request; the previous state is kept at +0xfc
    {
        const uint32_t st = m.rd<uint32_t>(obj + 0xf4), req = m.rd<uint32_t>(obj + 0xf8);
        m.wr<uint32_t>(obj + 0xfc, st);
        int32_t ns = -1;   // -1: the state word is left alone
        if (req != 0 && st != 0) ns = 0;
        else if (req != 1 && st != 1) ns = 1;
        else ns = 2;   // reached only for (req, st) = (0, 1) or (1, 0): the guest's own test against 2 can never fail here
        if (ns >= 0) m.wr<uint32_t>(obj + 0xf4, (uint32_t)ns);
    }
    // (4) without the reset bit the control record's double-buffered cell is toggled and filled
    if (!(a.w3 & 1u)) {
        if (const uint64_t ctl = m.rd<uint64_t>(obj + 0x40)) {
            const uint32_t b = m.rd<uint8_t>(ctl + 0x48);
            const uint32_t v = m.rd<uint32_t>(obj + 0xd0);
            const uint8_t nb = (uint8_t)(1u - b);
            m.wr<uint8_t>(ctl + 0x48, nb);
            m.wr<uint32_t>(ctl + (int64_t)(int8_t)nb * 32 + 0x24, v);
        }
    }
    if (!m.ok()) return early(OS_READ);
    // (5) clear fields
    {
        const uint32_t w = m.rd<uint32_t>(obj + 0xcc);
        m.wr<uint32_t>(obj + 0x104, 0);
        m.wr<uint32_t>(obj + 0xcc, w & 0xffff6fffu);
        if (const uint64_t rec = m.rd<uint64_t>(obj + 0x58)) {
            for (uint64_t off : {0x40ull, 0x48ull, 0x30ull, 0x38ull, 0x98ull, 0xa0ull, 0xa8ull}) m.wr<uint64_t>(rec + off, 0);
            m.wr<uint32_t>(rec + 0xb0, 0);
        }
        const int32_t state = m.rd<int32_t>(obj + 0xf4);
        m.wr<uint32_t>(obj + 0x110, 0);
        m.wr<uint32_t>(obj + (int64_t)state * 16 + 0x1a8, 0);
        m.wr<uint16_t>(obj + 0xc2, 0xffff);
        for (uint64_t off : {0x2feull, 0x306ull, 0x30eull, 0x316ull}) m.wr<uint8_t>(obj + off, 0xff);
    }
    if (!m.ok()) return early(OS_READ);
    // (6) the four child slots of the frame record get their reset; slot k is masked by bit k of the flags
    {
        uint64_t p = m.rd<uint64_t>(obj + 0x48);
        if (!m.ok()) return early(OS_READ);
        const uint64_t c0 = m.rd<uint64_t>(p + 0x28);
        if (c0 != 0 && (f & 1u) == 0) { reset_child(m, c0); p = m.rd<uint64_t>(obj + 0x48); }
        const uint64_t c1 = m.rd<uint64_t>(p + 0x30);
        if (c1 != 0 && (f & 2u) == 0) { reset_child(m, c1); p = m.rd<uint64_t>(obj + 0x48); }
        const uint64_t c2 = m.rd<uint64_t>(p + 0x38);
        if (c2 != 0 && (f & 4u) == 0) { reset_child(m, c2); p = m.rd<uint64_t>(obj + 0x48); }
        const uint64_t c3 = m.rd<uint64_t>(p + 0x40);
        if (c3 != 0 && (f & 8u) == 0) reset_child(m, c3);
    }
    if (!m.ok()) return early(OS_READ);
    // (7) one draw from the shared xorshift generator: stored as a float in [0, 1)
    {
        const uint64_t g = m.rd<uint64_t>(m.rd<uint64_t>(kRngCell));
        if (!m.ok()) return early(OS_READ);
        const uint32_t x = m.rd<uint32_t>(g), y = m.rd<uint32_t>(g + 4), z = m.rd<uint32_t>(g + 8), w = m.rd<uint32_t>(g + 12);
        const uint32_t t = x ^ (x << 11);
        const uint32_t n = (t >> 8) ^ (w >> 19) ^ t ^ w;
        m.wr<uint32_t>(g, y);
        m.wr<uint32_t>(g + 4, z);
        m.wr<uint32_t>(g + 8, w);
        m.wr<uint32_t>(g + 12, n);
        const float r = std::bit_cast<float>(0x3f800000u | (n >> 9)) + -1.0f;   // exact
        m.wr<uint32_t>(obj + 0x1f8, std::bit_cast<uint32_t>(r));
    }
    // (8) the frame record's own reads (checked to be guest memory) and the field copy
    uint64_t p20;
    uint32_t keep;
    {
        (void)m.rd<uint64_t>(obj + 0x20);
        p20 = m.rd<uint64_t>(obj + 0x48);
        const uint64_t rec = m.rd<uint64_t>(obj + 0x88);
        (void)m.rd<uint32_t>(rec + 0x12c);
        keep = m.rd<uint8_t>(obj + 0xb8);
        const uint32_t v = m.rd<uint32_t>(obj + 0xd0);
        m.wr<uint32_t>(p20 + 0xb8, v);
    }
    if (!m.ok()) return early(OS_READ);
    // (9) the four children: any present, unmasked child is handed to a translated callee
    for (unsigned k = 0; k < 4; k++) {
        if (f & (1u << k)) continue;
        if (m.rd<uint64_t>(p20 + 8 + 8 * k) != 0) return early(OS_CALL);
        if (!m.ok()) return early(OS_READ);
    }
    if ((f & 0xeu) != 0xeu) { out.set_x0 = 1; out.x0val = 0; }   // the walk's last load of a (null) child pointer into x0
    out.stage = 1;
    // (10) a second walk when the call word's bit 0 is clear and the compare byte matches (or the compare argument is negative)
    if (!(a.w2 & 1u)) {
        const bool match = (int32_t)a.w4 < 0 || a.w4 == keep;
        if (match) {
            const int8_t sel = m.rd<int8_t>(p20 + 0x95);
            if (!m.ok()) return early(OS_READ);
            if (sel >= 0) {
                const uint64_t link = m.rd<uint64_t>(p20 + 8 + 8 * (uint64_t)(sel < 4 ? sel : 0));
                if (!m.ok()) return early(OS_READ);
                if (link != 0) return early(OS_CALL);
            }
            out.stage = 2;
        }
    }
    return fin(OS_ANSWERED);
}

}   // namespace hl::app
