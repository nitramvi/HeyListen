// Copyright (C) 2026 Sacrappy
// Additional terms under GNU GPL v3 section 7(b): see ADDITIONAL-TERMS.md

// HeyListen native engine: the cloth integrate operator's general routine (hl/physics/IntegrateGen.h) with no game. A synthetic guest
// memory (a sparse 20 MB window of the guest's address space) holds one wave object, its owner with the weak-reference flags set, a
// direction list (none, one node, two nodes), the transform, the two accessors and the arrays of the particle loop. The reference is
// written here from the guest's instruction order with plain float operations (std::fmaf for the fused ones, the floor by std::floor
// instead of the guest's convert / compare idiom): a call the kernel answers must leave the same bytes in the whole window, a call it
// declines must leave the window untouched. The translated code's write-log replay (HL_REPLAY=0x8003dac0, host/hl_dac0.c) proves the
// kernel against the guest.
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <vector>

#include "hl/c/hl_dac0.h"
#include "hl/physics/IntegrateGen.h"

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

using namespace hl::physics;

#define CHECK(cond) do { if (!(cond)) { std::fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); std::exit(1); } } while (0)

namespace {

uint64_t rng_state = 0x9e3779b97f4a7c15ull;
uint32_t rnd() {
    rng_state = rng_state * 6364136223846793005ull + 1442695040888963407ull;
    return (uint32_t)(rng_state >> 33);
}
float frnd(float lo, float hi) { return lo + (hi - lo) * ((float)(rnd() & 0xffffff) / 16777216.0f); }

constexpr uint64_t BASE = 0x83e00000ull, SIZE = 0x01000000ull;   // the window: guest addresses BASE .. BASE + SIZE
std::vector<uint8_t> win;
uint8_t* mem() { return win.data() - BASE; }   // guest address a is mem() + a (only addresses inside the window are used)

template <class T> void put(uint64_t a, T v) { std::memcpy(mem() + a, &v, sizeof v); }
template <class T> T get(uint64_t a) { T v; std::memcpy(&v, mem() + a, sizeof v); return v; }
float getf(uint64_t a) { return get<float>(a); }

// where things live (all inside the window; the kernel's constant addresses are the guest's own)
constexpr uint64_t OBJ = 0x83f00000, OWNER = 0x83f01000, MAT = 0x83f02000, P4 = 0x83f03000, P5 = 0x83f03100, VT4 = 0x83f03200, VT5 = 0x83f03300,
                   CAP4 = 0x83f03400, CAP5 = 0x83f03500, ELEM = 0x83f04000, NODES = 0x83f05000, WEIGHTS = 0x83f10000, POS = 0x83f20000,
                   WEIGHTS5 = 0x83f30000, VEL = 0x83f40000;
constexpr uint64_t K_E4 = 0x83e600e4, SLOT_IDENT = 0x84cd74f8, SLOT_P4VT = 0x84cd6c90, SLOT_P5VT = 0x84cd6c98, SLOT_GUARD_A = 0x84cd6c18,
                   SLOT_GUARD_B = 0x84cd6e30, GUARD_BYTES = 0x84cd7000;
constexpr float TAU = 6.2831855f;   // 0x40c90fdb (the guest's immediate)
const float KE4 = std::nextafter(TAU, 7.0f);   // the table constant at 0x83e600e4: a different value, so a swap of the two is seen

int sin_cb(void*, float x, float* out) { *out = std::sin(x); return 1; }
int atan2_cb(void*, float, float, float, float*) { return 0; }
int frames_cb(void*, uint64_t, uint64_t, uint32_t, uint64_t) { return 0; }
int stores_made = 0;
void store_cb(void*, uint64_t a, const void* p, uint32_t n) {
    std::memcpy(mem() + a, p, n);
    stores_made++;
}

struct Cfg {
    int n = 40;
    int dirs = 0;            // 0: none, 1: one node with 1 element, 2: one node with 4 elements, 3: two nodes of 2
    bool bit3 = false;
    float ratio_num = 1.3f;  // [0x5c]
    float rate = 0.7f;       // [0x48]
    float dt = 0.016f;
    bool zero_some = true;
    bool alias = false;      // the velocity records overlap the weights
    bool vt_slow = false;    // a position accessor that is not the loop's fast one
};

struct Elem { uint32_t type; float speed; };

struct World {
    Cfg cfg;
    Elem el[4];
    float m[12];
    float kk, dir[3], phase, amp0, amp1, mscale, mix, vec60[3];
    float offs[3], scale5;
};

void build(World& w, const Cfg& cfg) {
    std::memset(win.data(), 0, win.size());
    w.cfg = cfg;
    // constants and slots
    put<uint64_t>(SLOT_IDENT, 0x839f0000ull);
    put<uint64_t>(SLOT_P4VT, 0x839f0010ull);
    put<uint64_t>(SLOT_P5VT, 0x839f0020ull);
    put<uint64_t>(SLOT_GUARD_A, GUARD_BYTES);
    put<uint64_t>(SLOT_GUARD_B, GUARD_BYTES + 8);
    put<uint8_t>(GUARD_BYTES, 1);
    put<uint8_t>(GUARD_BYTES + 8, 1);
    put<float>(K_E4, KE4);
    // the accessors: [p] -> vtable, vtable[0x10] = the default entries, vtable[0] = the fast marker
    put<uint64_t>(P4, VT4), put<uint64_t>(P5, VT5);
    put<uint64_t>(VT4 + 0x10, 0x839f0010ull), put<uint64_t>(VT5 + 0x10, 0x839f0020ull);
    put<uint64_t>(VT4, cfg.vt_slow ? 0x839fb4c1ull : 0x839fb4c0ull), put<uint64_t>(VT5, 0x839fb5f0ull);
    put<uint64_t>(P4 + 8, CAP4), put<uint64_t>(P5 + 8, CAP5);
    // the transform
    for (int i = 0; i < 12; i++) w.m[i] = frnd(-1.0f, 1.0f);
    w.m[3] = frnd(-5, 5), w.m[7] = frnd(-5, 5), w.m[11] = frnd(-5, 5);
    for (int i = 0; i < 12; i++) put<float>(MAT + 4 * i, w.m[i]);
    // the owner: every flag the weak-reference walks test is set; bits 0x94 / 0x95 are copied into the object's flags
    put<uint8_t>(OWNER + 0x94, 0), put<uint8_t>(OWNER + 0x95, cfg.bit3 ? 1 : 0);
    for (uint32_t o : {0x96u, 0x97u, 0x98u, 0x99u, 0x9au, 0x9bu, 0x9cu}) put<uint8_t>(OWNER + o, 1);
    put<uint32_t>(OWNER + 0x90, 0);   // the transform's mode word
    put<uint32_t>(OWNER + 0x8c, 0);   // the kind
    // the object
    w.kk = frnd(0.5f, 2.0f);
    for (int k = 0; k < 3; k++) w.dir[k] = frnd(0.2f, 1.0f);
    w.phase = frnd(0.0f, 5.0f);
    w.amp0 = frnd(0.2f, 1.0f), w.amp1 = frnd(0.2f, 1.0f), w.mscale = frnd(0.5f, 1.5f), w.mix = frnd(0.1f, 0.4f);
    for (int k = 0; k < 3; k++) w.vec60[k] = frnd(0.3f, 1.0f);
    put<int32_t>(OBJ + 0xb8, cfg.n);
    put<uint64_t>(OBJ + 8, OWNER);
    put<uint8_t>(OBJ + 0xbc, 0x01);
    for (int k = 0; k < 3; k++) put<float>(OBJ + 0x34 + 4 * k, w.dir[k]);
    put<float>(OBJ + 0x40, w.kk);
    put<float>(OBJ + 0x44, w.phase);
    put<float>(OBJ + 0x48, cfg.rate);
    put<float>(OBJ + 0x4c, w.amp0), put<float>(OBJ + 0x50, w.amp1), put<float>(OBJ + 0x54, w.mscale), put<float>(OBJ + 0x58, w.mix);
    put<float>(OBJ + 0x5c, cfg.ratio_num);
    for (int k = 0; k < 3; k++) put<float>(OBJ + 0x60 + 4 * k, w.vec60[k]);
    put<float>(OBJ + 0x78, w.m[3]), put<float>(OBJ + 0x7c, w.m[7]), put<float>(OBJ + 0x80, w.m[11]);
    // the wind of the step is the mover-less one: v = kk * dir (the owner has bit 1 clear: no wind of its own); "unchanged" so no parameter update
    for (int k = 0; k < 3; k++) put<float>(OBJ + 0x84 + 4 * k, w.kk * w.dir[k]);
    put<float>(OBJ + 0x90, frnd(0.0f, 1.0f));
    // the directions: types 6, 7, 0, 1 (the transform's third column, its negation, the wind's direction, its negation)
    static const uint32_t types[4] = {6, 7, 0, 1};
    const int cnt = cfg.dirs == 0 ? 0 : cfg.dirs == 1 ? 1 : 4;
    for (int k = 0; k < 4; k++) {
        w.el[k].type = types[k];
        w.el[k].speed = k == 1 ? 0.0f : frnd(0.3f, 3.0f);   // (one speed at zero: the loop does not divide by it)
        const uint64_t e = ELEM + 0x100 * k;
        put<uint8_t>(e + 0x40, 1), put<uint8_t>(e + 0x41, 1);
        put<uint32_t>(e + 0x3c, w.el[k].type);
        put<float>(e + 0x38, w.el[k].speed);
        put<uint64_t>(NODES + 0x200 + 8 * k, e);   // the handles, in order
    }
    // the list at owner + 0x38
    const uint64_t L1 = OWNER + 0x38;
    if (cfg.dirs == 3) {   // head holds elements 2 and 3, the tail (node 1) elements 0 and 1
        const uint64_t tail = NODES;
        put<uint32_t>(tail + 8, 2), put<uint64_t>(tail + 0x10, NODES + 0x200), put<uint64_t>(tail + 0x18, 0);
        put<uint32_t>(L1 + 8, 2), put<uint64_t>(L1 + 0x10, NODES + 0x200 + 16), put<uint64_t>(L1 + 0x18, tail);
    } else {
        put<uint32_t>(L1 + 8, cnt), put<uint64_t>(L1 + 0x10, NODES + 0x200), put<uint64_t>(L1 + 0x18, 0);
    }
    // the key list at owner + 0x60 stays empty (no parameter update is asked for)
    // the arrays of the loop
    put<uint64_t>(CAP4, WEIGHTS), put<uint64_t>(CAP4 + 8, POS);
    for (int k = 0; k < 3; k++) w.offs[k] = frnd(-1, 1), put<float>(CAP4 + 0x20 + 4 * k, w.offs[k]);
    put<uint8_t>(CAP4 + 0x30, 0);
    w.scale5 = frnd(0.5f, 1.5f);
    put<uint64_t>(CAP5, WEIGHTS5), put<uint64_t>(CAP5 + 0x10, cfg.alias ? WEIGHTS + 16 * 3 : VEL), put<float>(CAP5 + 0x2c, w.scale5);
    put<uint8_t>(CAP5 + 0x30, 0);
    for (int i = 0; i < cfg.n; i++) {
        const bool z = cfg.zero_some && (rnd() % 3 == 0);
        put<float>(WEIGHTS + 16 * i, z ? 0.0f : frnd(0.1f, 1.0f));
        for (int k = 0; k < 3; k++) put<float>(POS + 16 * i + 4 * k, frnd(-10, 10));
        put<float>(POS + 16 * i + 12, 1.0f);
        put<float>(WEIGHTS5 + 16 * i, frnd(0.1f, 1.0f));
        for (int k = 0; k < 4; k++) put<float>(VEL + 16 * i + 4 * k, frnd(-2, 2));
        put<float>(VEL + 16 * i + 12, 0.0f);
    }
}

GenArgs args_of(const World& w) {
    GenArgs a{};
    a.mem = mem();
    a.obj = OBJ, a.mat = MAT, a.p4 = P4, a.p5 = P5;
    a.dt = w.cfg.dt;
    a.fz = false;
    a.scratch = 0x83f06000;
    a.cb.user = nullptr;
    a.cb.sinf_ = sin_cb;
    a.cb.atan2_ = atan2_cb;
    a.cb.frames_ = frames_cb;
    a.cb.store = store_cb;
    return a;
}

// ---- the reference ----
float fl_tau(float u, float tau) { return (u - std::floor(u)) * tau; }
float fm(float x, float y, float z) { return std::fmaf(x, y, z); }
void normalize3(float& x, float& y, float& z) {
    float s = y * y;
    s = fm(x, x, s);
    s = fm(z, z, s);
    const float len = std::sqrt(s);
    if (!(len > 9.094947e-14f)) { x = y = z = 0.0f; return; }
    const float inv = 1.0f / len;
    x = inv * x, y = inv * y, z = inv * z;
}

// the expected state of the window after the call (the same bytes, but for what the guest stores)
void reference(const World& w, std::vector<uint8_t>& out) {
    out = win;
    auto P = [&](uint64_t a, auto v) { std::memcpy(out.data() + (a - BASE), &v, sizeof v); };
    const Cfg& c = w.cfg;
    const float dt = c.dt;
    uint8_t F = (uint8_t)(0x01 | (c.bit3 ? 0x08 : 0));
    P(OBJ + 0xbc, F);
    for (uint32_t o : {0x6cu, 0x70u, 0x74u}) P(OBJ + o, 0.0f);
    P(OBJ + 0x78, w.m[3]), P(OBJ + 0x7c, w.m[7]), P(OBJ + 0x80, w.m[11]);
    // the wind of the step
    const float vx = 0.0f + w.kk * w.dir[0], vy = 0.0f + w.kk * w.dir[1], vz = 0.0f + w.kk * w.dir[2];
    float lsq = vy * vy;
    lsq = fm(vx, vx, lsq);
    lsq = fm(vz, vz, lsq);
    const float len = std::sqrt(lsq);
    float nx = 0, ny = 0, nz = 0;
    if (len > 9.094947e-14f) { const float inv = 1.0f / len; nx = vx * inv, ny = vy * inv, nz = vz * inv; }
    P(OBJ + 0x84, vx), P(OBJ + 0x88, vy), P(OBJ + 0x8c, vz);
    // the step of the phase
    float ph = fm(c.rate, dt, w.phase);
    if (ph > 1000.0f) ph = ph - (float)(int)ph;
    P(OBJ + 0x44, ph);
    // the frame
    const int cnt = c.dirs == 0 ? 0 : c.dirs == 1 ? 1 : 4;
    float T[4][3];
    for (int k = 0; k < cnt && k < 4; k++) {
        float X, Y, Z;
        const uint32_t t = w.el[k].type;
        if (t == 6 || t == 7) X = w.m[2], Y = w.m[6], Z = w.m[10]; else X = nx, Y = ny, Z = nz;   // (types 0 / 1: the wind's direction of the elements' own sum)
        if (t == 1 || t == 7) X = -X, Y = -Y, Z = -Z;
        normalize3(X, Y, Z);
        T[k][0] = X, T[k][1] = Y, T[k][2] = Z;
    }
    // the wind rotated into the world (mode 0, kind 0)
    float a = w.vec60[0], b = w.vec60[1], cc = w.vec60[2];
    float q[3];
    {
        const float t0 = fm(w.m[0], a, b * w.m[1]), t1 = fm(w.m[4], a, b * w.m[5]), t2 = fm(w.m[8], a, b * w.m[9]);
        q[0] = fm(w.m[2], cc, t0), q[1] = fm(w.m[6], cc, t1), q[2] = fm(w.m[10], cc, t2);
    }
    // the loop
    bool w28 = false;
    float s14 = ph;
    if (c.bit3) {
        if (!(c.rate > 1.1920929e-07f)) w28 = true;
        else { const float r = c.ratio_num / c.rate; w28 = r != 1.0f; if (w28) s14 = ph * r; }
    }
    const float obj90 = getf(OBJ + 0x90);
    const float s4 = fm(w.mix, -2.0f, 1.0f), s2 = w.amp1 - w.amp0, s6 = 1.0f - s4;
    for (int i = 0; i < c.n; i++) {
        const float wt = getf(WEIGHTS + 16 * i);
        if (wt == 0.0f) continue;
        const float px = getf(POS + 16 * i) + w.offs[0], py = getf(POS + 16 * i + 4) + w.offs[1], pz = getf(POS + 16 * i + 8) + w.offs[2];
        const float dx = px - w.m[3], dy = py - w.m[7], dz = pz - w.m[11];
        float S1 = 0.0f, S2 = 0.0f;
        const float kE4 = KE4;
        if (cnt == 0) {
            const float dot = fm(nz, dz, fm(nx, dx, dy * ny));
            const float t = obj90 - dot;
            S1 = fl_tau(ph + t, TAU) + 0.0f;
            if (w28) S2 = fl_tau(s14 + t, kE4) + 0.0f;
        } else {
            // the element order: the tail's array first, then the head's (dirs == 3), else the one node's
            for (int k = 0; k < cnt; k++) {
                float t = obj90 - fm(T[k][2], dz, fm(T[k][0], dx, dy * T[k][1]));
                if (w.el[k].speed > 1.1920929e-07f) t = t / w.el[k].speed;
                const float term = fl_tau(ph + t, k == 3 ? kE4 : TAU);
                S1 = k == 0 ? term + 0.0f : S1 + term;
                if (w28) { const float t2 = fl_tau(s14 + t, kE4); S2 = k == 0 ? t2 + 0.0f : S2 + t2; }
            }
        }
        const float b1 = fm(std::sin(S1), 0.5f, 0.5f);
        const float b2 = w28 ? fm(std::sin(S2), 0.5f, 0.5f) : b1;
        const float amp = fm(s2, b1, w.amp0), mix = fm(s6, b2, s4);
        const float sx = (nx * amp + 0.0f) + q[0] * mix, sy = (ny * amp + 0.0f) + q[1] * mix, sz = (nz * amp + 0.0f) + q[2] * mix;
        const float vx_ = w.mscale * sx, vy_ = w.mscale * sy, vz_ = w.mscale * sz;
        const float m = getf(WEIGHTS5 + 16 * i) * w.scale5;
        const uint64_t vp = VEL + 16 * i;
        P(vp, getf(vp) + vx_ * m), P(vp + 4, getf(vp + 4) + vy_ * m), P(vp + 8, getf(vp + 8) + vz_ * m), P(vp + 12, getf(vp + 12) + 0.0f * m);
    }
}

int run_case(const Cfg& cfg, const char* name, bool expect_answer) {
    World w;
    build(w, cfg);
    const std::vector<uint8_t> before = win;
    std::vector<uint8_t> want;
    if (expect_answer) reference(w, want);
    stores_made = 0;
    const GenArgs a = args_of(w);
    const int why = integrate_gen(a);
    if (expect_answer) {
        if (why != GEN_OK) { std::fprintf(stderr, "case %s: declined (%d), expected an answer\n", name, why); return 1; }
        if (std::memcmp(win.data(), want.data(), win.size()) != 0) {
            size_t bad = 0;
            while (win[bad] == want[bad]) bad++;
            std::fprintf(stderr, "case %s: first differing byte at guest address %#llx (got %02x want %02x)\n", name, (unsigned long long)(BASE + bad), win[bad], want[bad]);
            return 1;
        }
    } else {
        if (why == GEN_OK) { std::fprintf(stderr, "case %s: answered, expected a decline\n", name); return 1; }
        if (std::memcmp(win.data(), before.data(), win.size()) != 0 || stores_made) { std::fprintf(stderr, "case %s: a decline changed memory\n", name); return 1; }
    }
    return 0;
}

// the guest's floor idiom against std::floor
void test_frac_tau() {
    int n = 0;
    for (int i = 0; i < 20000; i++) {
        const float u = frnd(-50.0f, 50.0f);
        bool ok = true;
        const float got = gen_frac_tau(u, TAU, &ok);
        const float fl = std::floor(u);
        const float want = (u - fl) * TAU;
        if (!ok) continue;   // (a zero fraction or an underflow is declined by the kernel)
        CHECK(std::memcmp(&got, &want, 4) == 0);
        n++;
    }
    CHECK(n > 19000);
    bool ok = true;
    (void)gen_frac_tau(3.0f, TAU, &ok);   // an exact integer: the fraction is zero: allowed
    (void)gen_frac_tau(-3.0f, TAU, &ok);
    CHECK(ok);
    (void)gen_frac_tau(3.0e9f, TAU, &ok);   // beyond the 32-bit convert: declined
    CHECK(!ok);
}

}   // namespace

int main() {
    win.assign(SIZE, 0);
    test_frac_tau();
    int bad = 0;
    for (int rep = 0; rep < 3; rep++) {
        for (int dirs = 0; dirs <= 3; dirs++) {
            for (int bit3 = 0; bit3 < 2; bit3++) {
                for (int ratio = 0; ratio < 3; ratio++) {
                    Cfg c;
                    c.dirs = dirs;
                    c.bit3 = bit3 != 0;
                    c.n = 1 + (int)(rnd() % 90);
                    c.rate = ratio == 2 ? 1.0e-8f : 0.7f;       // 2: the second phase's scale is not used (w28 on, unscaled)
                    c.ratio_num = ratio == 1 ? c.rate : 1.3f;   // 1: the ratio is exactly one (w28 off)
                    char name[64];
                    std::snprintf(name, sizeof name, "dirs%d bit3 %d ratio %d rep %d", dirs, bit3, ratio, rep);
                    bad += run_case(c, name, true);
                }
            }
        }
    }
    {   // no particle with a weight: only the object's own stores
        Cfg c;
        c.zero_some = false;
        c.n = 5;
        World w;
        build(w, c);
        for (int i = 0; i < 5; i++) put<float>(WEIGHTS + 16 * i, 0.0f);
        const std::vector<uint8_t> vel_before(win.begin() + (VEL - BASE), win.begin() + (VEL - BASE) + 80);
        const GenArgs a = args_of(w);
        CHECK(integrate_gen(a) == GEN_OK);
        CHECK(std::memcmp(win.data() + (VEL - BASE), vel_before.data(), 80) == 0);
    }
    {   // declines: the memory stays as it was
        Cfg c;
        c.alias = true;
        bad += run_case(c, "alias", false);
        Cfg d;
        d.vt_slow = true;
        bad += run_case(d, "slow accessor", false);
        Cfg e;
        e.dt = 1.0e-9f;
        bad += run_case(e, "tiny dt", false);
        Cfg f;
        f.dirs = 2;
        f.rate = 0.7f;
        World w;
        build(w, f);
        put<float>(OBJ + 0x34, std::numeric_limits<float>::quiet_NaN());   // a NaN operand: declined, nothing stored
        const std::vector<uint8_t> before = win;
        stores_made = 0;
        const GenArgs a = args_of(w);
        CHECK(integrate_gen(a) != GEN_OK);
        CHECK(std::memcmp(win.data(), before.data(), win.size()) == 0 && !stores_made);
    }
    if (bad) { std::fprintf(stderr, "%d case(s) failed\n", bad); return 1; }
    std::puts("dac0_test: ok");
    return 0;
}
