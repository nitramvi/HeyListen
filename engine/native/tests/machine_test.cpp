// Copyright (C) 2026 Sacrappy
// Additional terms under GNU GPL v3 section 7(b): see ADDITIONAL-TERMS.md

// HeyListen native engine: the register machine's primitives (hl/physics/Machine.h) against plain scalar references, with no game:
// lane shuffles, TBL, SHRN, SSRA, the pairwise add, the masked divide, flags, and the store overlay (what is written is exactly the
// dirty runs, reads see the overlay, the private stack is never committed).
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

#include "hl/physics/Machine.h"

using namespace hl::physics;
#define CHECK(c) do { if (!(c)) { std::fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #c); std::exit(1); } } while (0)

static void lanes(F4 v, float o[4]) { _mm_storeu_ps(o, v); }
static F4 mk(float a, float b, float c, float d) { return _mm_setr_ps(a, b, c, d); }

int main() {
    std::vector<uint8_t> mem(1 << 16, 0);
    Machine m(false, mem.data(), 0x8000);
    float o[4];
    lanes(Machine::ext<8>(mk(1, 2, 3, 4), mk(5, 6, 7, 8)), o); CHECK(o[0] == 3 && o[1] == 4 && o[2] == 5 && o[3] == 6);
    lanes(Machine::ext<4>(mk(1, 2, 3, 4), mk(5, 6, 7, 8)), o); CHECK(o[0] == 2 && o[1] == 3 && o[2] == 4 && o[3] == 5);
    lanes(Machine::ext8b<4>(mk(1, 2, 3, 4), mk(5, 6, 7, 8)), o); CHECK(o[0] == 2 && o[1] == 5 && o[2] == 0 && o[3] == 0);
    lanes(Machine::zip1_2s(mk(1, 2, 3, 4), mk(5, 6, 7, 8)), o); CHECK(o[0] == 1 && o[1] == 5 && o[2] == 0);
    lanes(Machine::zip2_2s(mk(1, 2, 3, 4), mk(5, 6, 7, 8)), o); CHECK(o[0] == 2 && o[1] == 6 && o[2] == 0);
    lanes(Machine::ins_d<1, 0>(mk(1, 2, 3, 4), mk(5, 6, 7, 8)), o); CHECK(o[0] == 1 && o[1] == 2 && o[2] == 5 && o[3] == 6);
    lanes(Machine::ins_d<0, 1>(mk(1, 2, 3, 4), mk(5, 6, 7, 8)), o); CHECK(o[0] == 7 && o[1] == 8 && o[2] == 3 && o[3] == 4);
    lanes(Machine::ins_s<1, 3>(mk(1, 2, 3, 4), mk(5, 6, 7, 8)), o); CHECK(o[0] == 1 && o[1] == 8 && o[2] == 3);
    lanes(m.faddp2(mk(1, 2, 9, 9), mk(10, 20, 9, 9)), o); CHECK(o[0] == 3 && o[1] == 30 && o[2] == 0 && o[3] == 0);
    uint8_t idx[16], t[16];
    for (int i = 0; i < 16; i++) { idx[i] = (uint8_t)(i < 8 ? 15 - i : 0xff); t[i] = (uint8_t)(i + 1); }
    F4 tv, iv, rv;
    std::memcpy(&tv, t, 16); std::memcpy(&iv, idx, 16); rv = Machine::tbl1(tv, iv);
    uint8_t r[16]; std::memcpy(r, &rv, 16);
    CHECK(r[0] == 16 && r[7] == 9 && r[8] == 0);
    const uint32_t w[4] = {0x12345678u, 0xffff0000u, 0, 0x00010000u};
    F4 wv; std::memcpy(&wv, w, 16);
    uint16_t h[8]; F4 sh = Machine::shrn4h<16>(wv); std::memcpy(h, &sh, 16);
    CHECK(h[0] == 0x1234 && h[1] == 0xffff && h[2] == 0 && h[3] == 1 && h[4] == 0);
    const uint32_t a2[2] = {100, 7}, b2[2] = {0xfffffff0u, 64};
    F4 av = _mm_castsi128_ps(_mm_set_epi32(0, 0, (int)a2[1], (int)a2[0])), bv = _mm_castsi128_ps(_mm_set_epi32(0, 0, (int)b2[1], (int)b2[0]));
    uint32_t s2[4]; F4 sr = Machine::ssra2s<1>(av, bv); std::memcpy(s2, &sr, 16);
    CHECK(s2[0] == 100u + (uint32_t)((int32_t)0xfffffff0 >> 1) && s2[1] == 7 + 32 && s2[2] == 0);
    // masked divide: x / 0 is an infinity and raises nothing, 0 / 0 the default NaN with IOC, others exact
    lanes(m.fdiv4(mk(1, 0, 6, -3), mk(0, 0, 3, -1.5f)), o);
    uint32_t b0; std::memcpy(&b0, &o[0], 4); CHECK(b0 == 0x7f800000u);
    std::memcpy(&b0, &o[1], 4); CHECK(b0 == 0x7fc00000u);
    CHECK(o[2] == 2 && o[3] == 2 && m.fpsr_or == 1 && m.ok());
    // flags
    m.flags_sub(5, 5, true); CHECK(m.cond(0) && m.cond(2) && m.cond(13) == true && !m.cond(12));
    m.flags_sub(1, 2, false); CHECK(m.cond(4) && m.cond(11) && m.cond(3) && !m.cond(10));
    // memory: private stack is not committed, overlay reads see writes, other stores go to the journal
    m.set_rec(0x1000); m.set_sol(0x2000);
    m.st32(0x1004, 0xdeadbeef); m.st8(0x1005, 0x77); m.st64(0x2008, 0x1122334455667788ull); m.st16(0x3000, 0xabcd); m.st64(0x7f00, 5);
    CHECK(m.ld32(0x1004) == 0xdead77efu && m.ld64(0x2008) == 0x1122334455667788ull && m.ld16(0x3000) == 0);   // (the journal is not read back)
    std::vector<std::pair<uint64_t, uint32_t>> runs;
    m.commit([&](uint64_t a, const uint8_t*, uint32_t n) { runs.push_back({a, n}); });
    CHECK(runs.size() == 3 && runs[0].first == 0x1004 && runs[0].second == 4 && runs[1].first == 0x2008 && runs[1].second == 8 && runs[2].first == 0x3000);
    std::printf("machine_test: ok\n");
    return 0;
}
