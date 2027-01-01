// Copyright (C) 2026 Sacrappy
// Additional terms under GNU GPL v3 section 7(b): see ADDITIONAL-TERMS.md

// HeyListen native engine: the node tick, guest function 0x800e98c0(node, rec): one step of the game's state-graph walk.
// Our reading of what it does (docs/native-engine/b2-g2.md has the table): it gates on the node's flags, lets the observer and the
// profiler ring see the node, visits the node's children once a frame (their frame stamp), runs the node's own virtual update (or,
// when its flag 10 is set, the byte-code program of its components first), copies the node's input buffer, builds the node's
// state from its linked child, calls its two state virtuals, and repeats while its flag 4 is set. Every other function it uses is
// called back in the translated code (hl_nodetick_env::call); only its own body is native. Guest memory is read and written in
// the order and widths the guest does; nothing is cached across a call. A function pointer the guest compares with a known
// target to take an inlined copy of it is simply called here: the inlined copy and the callee do the same thing.
#include "hl/logic/NodeTick.h"

#include <bit>
#include <cstring>

#include "hl/c/hl_nodetick.h"

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

namespace hl::logic {

namespace {
inline bool is_nan(uint32_t b) { return (b & 0x7fffffffu) > 0x7f800000u; }
inline bool is_snan(uint32_t b) { return is_nan(b) && !(b & 0x400000u); }
}   // namespace

uint32_t fmul32(uint32_t a, uint32_t b, bool fz, uint32_t* fpsr) {
    if (fz) {
        if ((a & 0x7f800000u) == 0 && (a & 0x7fffffu)) { a &= 0x80000000u; *fpsr |= kFpsrIdc; }
        if ((b & 0x7f800000u) == 0 && (b & 0x7fffffu)) { b &= 0x80000000u; *fpsr |= kFpsrIdc; }
    }
    if (is_nan(a) || is_nan(b)) {
        uint32_t r = 0;
        if (is_snan(a)) r = a; else if (is_snan(b)) r = b; else r = is_nan(a) ? a : b;
        if (is_snan(a) || is_snan(b)) *fpsr |= kFpsrIoc;
        return r | 0x400000u;
    }
    const bool ai = (a & 0x7fffffffu) == 0x7f800000u, bi = (b & 0x7fffffffu) == 0x7f800000u;
    const bool az = (a & 0x7fffffffu) == 0, bz = (b & 0x7fffffffu) == 0;
    if ((ai && bz) || (bi && az)) { *fpsr |= kFpsrIoc; return 0x7fc00000u; }
    const float fa = std::bit_cast<float>(a), fb = std::bit_cast<float>(b);
    const float r = fa * fb;
    uint32_t rb = std::bit_cast<uint32_t>(r);
    if (ai || bi) return rb;   // infinity (exact)
    const double p = (double)fa * (double)fb;   // 24 x 24 bits: exact in a double
    const bool inexact = (double)r != p;
    if ((rb & 0x7f800000u) == 0x7f800000u) { *fpsr |= kFpsrOfc | kFpsrIxc; return rb; }
    if ((rb & 0x7f800000u) == 0 && (rb & 0x7fffffu)) {   // a subnormal result
        if (fz) { *fpsr |= kFpsrUfc; return rb & 0x80000000u; }
        if (inexact) *fpsr |= kFpsrUfc;
    } else if ((rb & 0x7fffffffu) == 0 && p != 0.0) {   // underflowed to zero
        *fpsr |= kFpsrUfc;
    }
    if (inexact) *fpsr |= kFpsrIxc;
    return rb;
}

int32_t arm_srem(int32_t a, int32_t b) {
    if (b == 0) return a;
    if (b == -1) return 0;   // a - (-a) * -1 with wrap: INT_MIN gives INT_MIN / -1 = INT_MIN, so INT_MIN - INT_MIN * -1 = 0
    return a - (a / b) * b;
}

namespace {

constexpr uint64_t kObsCall = 0x837cbf80ull;      // the profiler's scope call (when the ring is on)
constexpr uint64_t kAfterRun = 0x800ded70ull;     // the call at the end of a node whose flag 14 and 7 were set
constexpr uint64_t kLateStep = 0x800de9f0ull;     // the call when flag 6 is set and the node has no flag 11 in its high byte
constexpr uint64_t kProgram = 0x80770ac0ull;      // the virtual 0xc8 that runs the byte-code programs
constexpr uint64_t kGetA = 0x8058fe30ull, kGetB1 = 0x837cfe00ull, kGetB2 = 0x837cf070ull;   // the component list's accessors (known)
constexpr uint64_t kSyncA = 0x8076dd30ull, kSyncB = 0x8076ddd0ull;   // the input buffer's sync (known: the copy is done here)
constexpr uint64_t kOp1ee1f0 = 0x837ee1f0ull, kOp1ee310 = 0x837ee310ull, kOp1ee3c0 = 0x837ee3c0ull, kOp1ee440 = 0x837ee440ull;

struct Tick {
    hl_nodetick_env& e;
    const uint64_t rec;

    uint8_t r8(uint64_t a) const { return e.mem[a]; }
    uint16_t r16(uint64_t a) const { uint16_t v; std::memcpy(&v, e.mem + a, 2); return v; }
    uint32_t r32(uint64_t a) const { uint32_t v; std::memcpy(&v, e.mem + a, 4); return v; }
    uint64_t r64(uint64_t a) const { uint64_t v; std::memcpy(&v, e.mem + a, 8); return v; }
    // stores to game memory (logged by the host); fw*: to this call's own frame (below the entry stack pointer, dead data)
    void st8(uint64_t a, uint8_t v) { e.store(e.user, a, &v, 1); }
    void st16(uint64_t a, uint16_t v) { e.store(e.user, a, &v, 2); }
    void st32(uint64_t a, uint32_t v) { e.store(e.user, a, &v, 4); }
    void st64(uint64_t a, uint64_t v) { e.store(e.user, a, &v, 8); }
    void fw8(uint64_t a, uint8_t v) { e.mem[a] = v; }
    void fw32(uint64_t a, uint32_t v) { std::memcpy(e.mem + a, &v, 4); }
    void fw64(uint64_t a, uint64_t v) { std::memcpy(e.mem + a, &v, 8); }

    uint64_t call(uint64_t fn, uint64_t sp, uint64_t a0 = 0, uint64_t a1 = 0, uint64_t a2 = 0, uint64_t a3 = 0, unsigned n = 4) {
        const uint64_t a[4] = {a0, a1, a2, a3};
        e.virtual_calls++;
        return e.call(e.user, fn, sp, a, n);
    }
    uint64_t vslot(uint64_t obj, uint64_t off) const { return r64(r64(obj) + off); }
    static uint32_t bfi30(uint32_t w, uint32_t v) { return (w & 0x3fffffffu) | ((v & 3u) << 30); }

    // the id (a 16-bit entry) of the node's linked child in the graph's link table, as the guest computes its address
    uint64_t link_id_addr(uint64_t node) const {
        const uint64_t g = r64(node + 8);
        const uint64_t t = r64(g + 0x10);
        const uint64_t base = r64(t + 0x10);
        const uint64_t rec12 = r64(t + 0x48) + (uint64_t)r16(node + 0x1c) * 0x3c;
        const uint64_t blk = base + (uint64_t)(int64_t)(int32_t)r32(rec12 + 0x14);
        const uint64_t k = (uint64_t)r8(blk + 0x95) + (uint64_t)r8(node + 0x1e);
        const uint64_t off = (uint64_t)(int64_t)(int32_t)r32(blk + k * 4 + 0xa4);
        return base + off;
    }
    uint64_t node_of(uint64_t graph, uint32_t id) const {   // table of node pointers: count at +0x60, array at +0x68
        const uint32_t n = r32(graph + 0x60);
        if (n <= id) id = 0;
        return r64(r64(graph + 0x68) + (uint64_t)id * 8);
    }

    uint64_t get_list(uint64_t comp_owner, uint64_t sp) {   // the owner's accessor of its component list (vtable +0x58)
        const uint64_t fn = vslot(comp_owner, 0x58);
        if (fn == kGetA) return r64(comp_owner + 0x18);
        if (fn == kGetB1 || fn == kGetB2) return r64(comp_owner + 8);
        return call(fn, sp, comp_owner, 0, 0, 0, 1);
    }

    void tick(uint64_t node, uint64_t sp_entry);
    void program(uint64_t node, uint32_t w22, uint64_t fsp);
    void run_program(uint64_t pc0, uint64_t fsp, uint64_t r50);
    void op_move(uint64_t I, uint64_t fsp);
    void op_call(uint64_t I, uint64_t fsp);
    void op_vscale(uint64_t I, uint64_t fsp);
    bool op_cond(uint64_t I, uint64_t fsp);   // true: take the jump
    void sync_input(uint64_t node, uint64_t fsp);
    void state_from_child(uint64_t node, uint64_t child, uint64_t fsp);
    void late_virtuals(uint64_t node, uint64_t fsp);
};

void Tick::sync_input(uint64_t node, uint64_t fsp) {
    const uint64_t x0 = r64(node + 0x10);
    if (!x0) return;
    const uint64_t fn = vslot(x0, 0x38);
    if (fn != kSyncA && fn != kSyncB) { call(fn, fsp, x0, 0, 0, 0, 1); return; }
    const uint64_t src = r64(x0 + 0x10);
    if (!src) return;
    const uint16_t stamp = (uint16_t)r32(r64(r64(0x84c9db18ull)) + 0x38);   // (the frame counter the sync stamps)
    const uint32_t size = r16(x0 + 0x1a);
    if (size & 3) {
        const uint64_t dst = r64(x0 + 8);
        uint64_t i = 0;
        do {
            uint8_t a = r8(dst + i);
            if (a != r8(src + i)) { st16(x0 + 0x1c, stamp); a = r8(src + i); }
            st8(dst + i, a);
            i++;
        } while (i < r16(x0 + 0x1a));
    } else if (size >= 4) {
        const uint64_t dst = r64(x0 + 8);
        uint64_t i = 0;
        do {
            uint32_t a = r32(dst + i * 4);
            if (a != r32(src + i * 4)) { st16(x0 + 0x1c, stamp); a = r32(src + i * 4); }
            st32(dst + i * 4, a);
            i++;
        } while (i < (uint32_t)(r16(x0 + 0x1a) >> 2));
    }
}

// the node takes the state of its linked child's virtual (+0x80) answer
void Tick::state_from_child(uint64_t node, uint64_t child, uint64_t fsp) {
    const uint64_t fn = vslot(child, 0x80);
    uint32_t w0;
    if (fn == r64(0x84cb7ae0ull)) {
        if (r8(child + 0x1e) == 0xff) {
            w0 = (r32(child + 0x18) >> 14) & 2u;
        } else {
            const uint64_t c2 = node_of(r64(child + 8), r16(link_id_addr(child)));
            w0 = (uint32_t)call(vslot(c2, 0x80), fsp, c2, 0, 0, 0, 1);
            st32(c2 + 0x18, bfi30(r32(c2 + 0x18), w0));
        }
    } else if (fn == r64(0x84c9d9e8ull)) {
        w0 = r32(child + 0x18) >> 30;
    } else {
        w0 = (uint32_t)call(fn, fsp, child, 0, 0, 0, 1);
    }
    st32(child + 0x18, bfi30(r32(child + 0x18), w0));
    const uint32_t f = r32(node + 0x18);
    st32(node + 0x18, (f & 0xfffffff7u) | (w0 == 3 ? 8u : 0u));
}

// vtable +0xb0 (the post-update), when it is the one that answers by the state of the node's own link
void Tick::late_virtuals(uint64_t node, uint64_t fsp) {
    const uint64_t vt0 = r64(node);
    const uint64_t fn = r64(vt0 + 0xb0);
    uint64_t vt = vt0;
    if (fn != r64(0x84c9da00ull)) {
        if (fn != r64(0x84cb7b28ull)) {
            call(fn, fsp, node, 0, 0, 0, 1);
        } else {
            const uint32_t w10 = r32(node + 0x18);
            if ((w10 & 0x8100000u) == 0x8000000u) {
                bool second = false;
                if (r8(node + 0x1e) == 0xff) {
                    second = (w10 & 0x8000u) != 0;
                } else {
                    const int32_t id = (int16_t)r16(link_id_addr(node));
                    const uint64_t c = id < 0 ? 0 : node_of(r64(node + 8), (uint32_t)id);
                    const uint64_t f2 = vslot(c, 0x80);
                    uint32_t w0;
                    if (f2 == r64(0x84c9d9e8ull)) w0 = r32(c + 0x18) >> 30;
                    else w0 = (uint32_t)call(f2, fsp, c, 0, 0, 0, 1);
                    st32(c + 0x18, bfi30(r32(c + 0x18), w0));
                    second = ((1u << (w0 & 31)) & 0xcu) != 0;
                }
                if (second) {
                    const uint32_t w = (uint32_t)call(vslot(node, 0x80), fsp, node, 0, 0, 0, 1);
                    const uint32_t f = bfi30(r32(node + 0x18), w);
                    st32(node + 0x18, f);
                    if (!(((1u << (w & 31)) & 0xcu))) st32(node + 0x18, f | 0x10u);
                }
            }
        }
        vt = r64(node);
    }
    const uint64_t f50 = r64(vt + 0x50);
    if (f50 != r64(0x84c9d9d8ull)) call(f50, fsp, node, rec, 0, 0, 2);
}

void Tick::tick(uint64_t node, uint64_t sp_entry) {
    if (r8(node + 0x1f) & 1) return;
    e.nodes++;
    const uint64_t fsp = sp_entry - 0x130;   // the guest's frame: the byte-code interpreter's state lives in it, and the callees' below
    const uint64_t W = r64(rec);
    const uint64_t obs = r64(r64(r64(node + 8) + 8) + 0x40);
    if (r64(W) != 0) call(kObsCall, fsp, r64(W), 1, node, 0, 3);
    if (obs) call(vslot(obs, 0x30), fsp, obs, node, 0, 0, 2);
    uint32_t flags = r32(node + 0x18);
    bool after_run = false;   // x25 of the guest
    if ((flags & 0x80) && !(r8(node + 0x1f) & 2) && !(r8(rec + 0x10) & 1)) {
        if (flags & 0x4000) {
            after_run = true;
        } else {
            const uint64_t g1 = r64(r64(node + 8) + 0x10);
            const uint64_t c = r64(g1 + 0x48) + (uint64_t)r16(node + 0x1c) * 0x3c;
            if (r16(c + 0x26) != 0) {
                uint64_t i = 0;
                uint32_t n;
                do {
                    const uint64_t slot = r64(g1 + 0x38) + (i + r16(c + 0x24)) * 4;
                    const int64_t id = (int16_t)r16(slot);
                    const uint64_t g = r64(node + 8);
                    const uint32_t cnt = r32(g + 0x28), stamp = r32(g + 0xd0);
                    const uint64_t arr = r64(g + 0x30);
                    const uint64_t ent = arr + (uint64_t)(cnt > (uint32_t)id ? id : 0) * 0x18;
                    if (r32(ent + 0xc) != stamp) {
                        const uint64_t child = r64(ent);
                        st32(ent + 0xc, stamp);
                        if (child) tick(child, fsp);
                    }
                    i++;
                    n = r16(c + 0x26);
                } while ((uint32_t)i < n);
            }
        }
    }
    for (;;) {
        flags = r32(node + 0x18);
        st32(node + 0x18, flags & 0xffffffefu);
        if (obs) call(vslot(obs, 0x18), fsp, obs, node, 0, 0, 2);
        st32(W + 8, r32(W + 8) + 1);
        const uint64_t W0 = r64(W);
        if (W0) {
            const int32_t cnt = (int32_t)r32(W0 + 0x18010);
            if (cnt <= 0xfff) {
                const uint64_t x10 = (uint32_t)cnt < 0x1000u ? W0 + (uint64_t)(uint32_t)cnt * 0x18 : W0;
                st32(x10 + 0x14, 0);
                st64(x10, 0);
                st64(x10 + 8, 0);
                st32(W0 + 0x18010, r32(W0 + 0x18010) + 1);
            }
        }
        if (!(r8(node + 0x1f) & 4)) {
            const uint32_t w22 = r32(node + 0x18);
            if (w22 & 0x400) program(node, w22, fsp);
            const uint64_t vt = r64(node);
            uint64_t fn = r64(vt + 0x40);
            if (fn == r64(0x84c9db00ull)) fn = r64(vt + 0xf0);
            call(fn, fsp, node, rec, 0, 0, 2);
        }
        if (r8(node + 0x19) & 8) sync_input(node, fsp);
        if ((r8(node + 0x18) & 0x40) && !(r8(node + 0x1f) & 8)) call(kLateStep, fsp, node, rec, 0, 0, 2);
        if (!(r8(node + 0x1f) & 0x20)) {
            const uint64_t fb8 = vslot(node, 0xb8);
            bool link;
            if (fb8 == r64(0x84c9da08ull)) link = true;
            else if (fb8 == r64(0x84ca3790ull) || fb8 == r64(0x84cb7b40ull)) link = false;
            else link = !(call(fb8, fsp, node, 0, 0, 0, 1) & 1);
            if (link && r8(node + 0x1e) != 0xff) {
                const uint32_t id = r16(link_id_addr(node));
                uint64_t child = 0;
                if (id <= 0x7ffe) child = node_of(r64(node + 8), id);
                tick(child, fsp);
                if (r8(node + 0x19) & 0x10) state_from_child(node, child, fsp);
            }
            late_virtuals(node, fsp);
        }
        flags = r32(node + 0x18);
        if (!(flags & 2)) {
            flags |= 2;
            st32(node + 0x18, flags);
            if (after_run) {
                call(kAfterRun, fsp, node, 0, 0, 0, 1);
                flags = r32(node + 0x18);
            }
        }
        if (!(flags & 0x10)) {
            if ((flags & 0x100) && !(r8(node + 0x1f) & 0x10)) call(vslot(node, 0x90), fsp, node, 0, 0, 0, 1);
            return;
        }
    }
}

// the byte-code programs of the node's components (flag 10): the guest's own interpreter
void Tick::program(uint64_t node, uint32_t w22, uint64_t fsp) {
    e.vm_nodes++;
    const uint64_t fn = vslot(node, 0xc8);
    if (fn != kProgram) {
        call(fn, fsp, node, 0, (w22 >> 14) & 1, 0, 3);
        return;
    }
    const uint64_t owner = r64(node + 0x10);
    if (!owner) return;
    if (!get_list(owner, fsp)) return;
    const uint64_t g = r64(node + 8), owner2 = r64(node + 0x10);
    const uint64_t g1 = r64(g + 0x10);
    const uint64_t r50 = r64(g1 + 0x50), r58 = r64(g1 + 0x58);
    // the interpreter's frame (the helpers read it through the pointer they are given)
    for (uint64_t o = 0x30; o < 0xc0; o += 8) fw64(fsp + o, 0);
    fw8(fsp + 0x30, 0);
    fw64(fsp + 0x38, r50);
    fw64(fsp + 0x40, r58);
    fw64(fsp + 0x48, r64(g + 0x20));
    fw64(fsp + 0x50, r64(g + 8));
    fw32(fsp + 0x58, 1);
    fw64(fsp + 0x60, 0);
    fw64(fsp + 0x68, r64(g + 0xb8));
    fw64(fsp + 0x90, r50 + r32(r50 + 0x24));
    fw64(fsp + 0x98, r50 + r32(r50 + 0x28));
    fw64(fsp + 0xa0, fsp + 0x30);
    fw32(fsp + 0xb0, 0x10);
    fw32(fsp + 0xb8, r32(g + 0xdc));
    const uint64_t list = get_list(owner2, fsp);
    const int64_t count = (int32_t)r32(list);
    if ((uint32_t)count == 0) return;
    const uint64_t arr = r64(list + 8), end = arr + (uint64_t)count * 8;
    for (uint64_t p = arr; p != end; p += 8) {
        const uint64_t comp = r64(p);
        if (w22 & 0x4000) {
            if ((int32_t)r32(comp + 0x30) >= 0) continue;
        }
        // the component's program: its entry in the program tables
        uint64_t pc0 = 0;
        uint32_t w9 = 0;
        const int64_t k = (int32_t)r32(comp + 0x28);
        const uint64_t t1 = r50 + r32(r50 + 0x18);
        if ((int32_t)r32(t1) > k) {
            const uint64_t ent = t1 + (uint64_t)(k * 0x1c);
            const int64_t m = (int32_t)r32(ent + 0xc);
            const uint64_t t2 = r50 + r32(r50 + 0x1c);
            if ((int32_t)r32(t2) > m) {
                w9 = r32(ent + 0x10);
                pc0 = t2 + (uint64_t)(m * 8) + 4;
            }
        }
        fw64(fsp + 0x60, pc0);
        fw64(fsp + 0x80, r64(comp + 0x10));
        fw64(fsp + 0x88, r64(comp + 8));
        fw32(fsp + 0xb4, w9);
        fw64(fsp + 0x70, r64(comp + 0x18));
        fw64(fsp + 0x78, r64(comp + 0x20));
        if (w22 & 0x4000) {
            call(0x80770f00ull, fsp, fsp + 0x60, 0, 0, 0, 1);   // (x0 = &pc, the frame's +0x60)
            continue;
        }
        if (pc0) run_program(pc0, fsp, r50);
    }
}

// operand base of a data type byte, as the guest's operand switches choose it
struct Bases {
    uint64_t A, C0, B8, B0, A8, A0, V;
};

void Tick::op_move(uint64_t I, uint64_t fsp) {
    const Bases F{r64(fsp + 0x68), r64(fsp + 0x70), r64(fsp + 0x78), r64(fsp + 0x80), r64(fsp + 0x88), r64(fsp + 0x90), r64(fsp + 0xa8)};
    const uint8_t sub = r8(I + 1), b2 = r8(I + 2), b3 = r8(I + 3);
    const uint16_t h4 = r16(I + 4), h6 = r16(I + 6);
    auto vcall = [&](uint64_t off, uint64_t a1 = 0) { return call(vslot(F.V, off), fsp, F.V, a1, 0, 0, 2); };
    switch (sub) {
    case 2: {   // a byte
        uint64_t dst = 0;
        if (b2 < 7) {
            if (b2 == 5) dst = F.B0 + h4; else if (b2 == 2) dst = F.A + h4;
        } else if (b2 == 7) dst = F.C0 + h4;
        else if (b2 == 8) dst = F.B8 + h4;
        else if (b2 == 9) dst = vcall(0x58);
        uint8_t v;
        if (b3 < 3) {
            if (b3 != 2) v = (r16(I + 6) != 0) ? 1 : 0;
            else v = r8(F.A + h6);
        } else if (b3 > 6) {
            if (b3 == 7) v = r8(F.C0 + h6);
            else v = r8(vcall(b3 == 9 ? 0x58 : 0x28));
        } else {
            const uint64_t base = b3 == 6 ? F.A8 : b3 == 3 ? F.A0 : F.B0;
            v = r8(base + h6);
        }
        st8(dst, v);
        break;
    }
    case 3: {   // a 32-bit word
        uint64_t dst = 0;
        if (b2 == 2) dst = F.A + h4;
        else if (b2 > 6) {
            if (b2 == 7) dst = F.C0 + h4;
            else if (b2 == 8) dst = F.B8 + h4;
            else if (b2 == 9) dst = vcall(0x40);
        } else if (b2 == 5) dst = F.B0 + h4;
        uint32_t v;
        if (b3 == 0) v = h6;
        else if (b3 < 6) v = r32((b3 == 2 ? F.A : b3 == 3 ? F.A0 : F.B0) + h6);
        else if (b3 < 7) v = r32(F.A8 + h6);
        else if (b3 == 7) v = r32(F.C0 + h6);
        else v = r32(vcall(b3 == 9 ? 0x40 : 0x10));
        st32(dst, v);
        break;
    }
    case 4: {
        const uint64_t pa = call(kOp1ee3c0, fsp, b2, h4, fsp + 0x60, 0, 3);
        const uint64_t pb = call(kOp1ee440, fsp, b3, h6, fsp + 0x60, fsp + 0xc4, 4);
        st32(pa, r32(pb));
        break;
    }
    case 5: {   // a float
        uint64_t dst = 0;
        if (b2 < 7) {
            if (b2 == 5) dst = F.B0 + h4; else if (b2 == 2) dst = F.A + h4;
        } else if (b2 == 7) dst = F.C0 + h4;
        else if (b2 == 8) dst = F.B8 + h4;
        else if (b2 == 9) {
            if ((int16_t)h4 < 0) dst = vcall(0x68, h4 & 0xff) + ((h4 & 0x7f00u) >> 8);
            else dst = vcall(0x50);
        }
        uint32_t v;
        if (b3 < 5) {
            if (b3 == 2) v = r32(F.A + h6);
            else if (b3 == 3) v = r32(F.A0 + h6);
            else v = std::bit_cast<uint32_t>((float)h6);   // ucvtf of a 16-bit value: exact
        } else if (b3 > 6) {
            if (b3 == 7) v = r32(F.C0 + h6);
            else if ((int16_t)h6 < 0) v = r32(vcall(b3 == 9 ? 0x68 : 0x38, h6 & 0xff) + ((h6 & 0x7f00u) >> 8));
            else v = r32(vcall(b3 == 9 ? 0x50 : 0x20));
        } else {
            v = r32((b3 == 6 ? F.A8 : F.B0) + h6);
        }
        st32(dst, v);
        break;
    }
    case 6: {   // a 64-bit word (a pointer)
        uint64_t dst = 0;
        if (b2 == 5) dst = F.B0 + h4;
        else if (b2 < 8) {
            if (b2 == 2) dst = F.A + h4; else if (b2 == 7) dst = F.C0 + h4;
        } else if (b2 == 8) dst = F.B8 + h4;
        else if (b2 == 9) dst = vcall(0x60);
        uint64_t v;
        if (b3 == 1) v = r64(fsp + 0x98) + h6;   // (an address: the constant area's base plus the offset, not a load)
        else if (b3 == 2) v = r64(F.A + h6);
        else if (b3 < 6) {
            if (b3 == 4) v = r64(r64(fsp + 0x98) + (uint64_t)(int64_t)(int32_t)r32(F.A0 + h6));
            else v = r64(F.B0 + h6);
        } else if (b3 < 9) {
            v = r64((b3 == 6 ? F.A8 : F.B8) + h6);
        } else {
            v = r64(vcall(b3 == 9 ? 0x60 : 0x30));
        }
        st64(dst, v);
        break;
    }
    case 7: {   // three floats (12 bytes)
        uint64_t dst = 0;
        if (b2 == 5) dst = F.B0 + h4;
        else if (b2 > 6) {
            if (b2 == 7) dst = F.C0 + h4;
            else if (b2 == 8) dst = F.B8 + h4;
            else if (b2 == 9) dst = vcall(0x68);
        } else if (b2 == 2) dst = F.A + h4;
        uint64_t src;
        if (b3 == 2) src = F.A + h6;
        else if (b3 < 7) src = (b3 == 6 ? F.A8 : b3 == 3 ? F.A0 : F.B0) + h6;
        else if (b3 == 7) src = F.C0 + h6;
        else src = vcall(b3 == 9 ? 0x68 : 0x38);
        const uint64_t lo = r64(src);
        const uint32_t hi = r32(src + 8);
        st32(dst + 8, hi);
        st64(dst, lo);
        break;
    }
    default:
        break;
    }
}

// 0x1b: call a function object on a destination slot of the data
void Tick::op_call(uint64_t I, uint64_t fsp) {
    fw8(fsp + 0x30, r8(I + 1));
    const uint64_t tbl = r64(fsp + 0x40);
    uint32_t idx = r32(I + 4);
    if (!(idx < r32(tbl))) idx = 0;
    const int32_t v = (int32_t)r32(r64(tbl + 8) + (uint64_t)(int64_t)(int32_t)idx * 4);
    if (v < 0) return;
    const uint64_t ent = r64(r64(r64(0x84cb7e80ull)) + 8);
    const uint64_t entry = r64(ent + (uint64_t)(uint32_t)v * 8);
    const uint64_t fnp = r64(entry + 8);
    const uint64_t dst = r64(fsp + 0x68) + r16(I + 2);
    if (fnp == 0) {
        const uint64_t obj = r64(entry + 0x10);
        call(vslot(obj, 0x10), fsp, obj, dst, 0, 0, 2);
    } else {
        call(fnp, fsp, dst, r64(fsp + 0xa0), 0, 0, 2);
    }
}

// 0x0c: scale a three-float vector in place by a float
void Tick::op_vscale(uint64_t I, uint64_t fsp) {
    const Bases F{r64(fsp + 0x68), r64(fsp + 0x70), r64(fsp + 0x78), r64(fsp + 0x80), r64(fsp + 0x88), r64(fsp + 0x90), r64(fsp + 0xa8)};
    const uint8_t b2 = r8(I + 2), b3 = r8(I + 3);
    const uint16_t h4 = r16(I + 4), h6 = r16(I + 6);
    auto vcall = [&](uint64_t off, uint64_t a1 = 0) { return call(vslot(F.V, off), fsp, F.V, a1, 0, 0, 2); };
    uint64_t dst = 0;
    if (b2 == 2) dst = F.A + h4;
    else if (b2 < 8) {
        if (b2 == 5) dst = F.B0 + h4; else if (b2 == 7) dst = F.C0 + h4;
    } else if (b2 == 8) dst = F.B8 + h4;
    else if (b2 == 9) dst = vcall(0x68);
    uint64_t src;
    if (b3 < 6) src = (b3 == 2 ? F.A : b3 == 3 ? F.A0 : F.B0) + h6;
    else if (b3 < 7) src = F.A8 + h6;
    else if (b3 == 7) src = F.C0 + h6;
    else if (b3 == 10) {
        if ((int16_t)h6 >= 0) src = vcall(0x20);
        else src = vcall(0x38, h6 & 0xff) + ((h6 >> 8) & 0x7f);
    } else {
        if ((int16_t)h6 < 0) src = vcall(0x68, h6 & 0xff) + ((h6 & 0x7f00u) >> 8);
        else src = vcall(0x50);
    }
    const uint32_t s = r32(src);
    const uint32_t d0 = r32(dst), d1 = r32(dst + 4);
    const uint32_t m1 = fmul32(s, d1, e.fz != 0, &e.fpsr);
    const uint32_t m0 = fmul32(s, d0, e.fz != 0, &e.fpsr);
    st32(dst, m0);
    st32(dst + 4, m1);
    const uint32_t d2 = r32(dst + 8);
    st32(dst + 8, fmul32(s, d2, e.fz != 0, &e.fpsr));
}

// 0x1c: true when the jump is taken
bool Tick::op_cond(uint64_t I, uint64_t fsp) {
    const Bases F{r64(fsp + 0x68), r64(fsp + 0x70), r64(fsp + 0x78), r64(fsp + 0x80), r64(fsp + 0x88), r64(fsp + 0x90), r64(fsp + 0xa8)};
    const uint8_t b2 = r8(I + 2);
    const uint16_t h4 = r16(I + 4);
    uint8_t v;
    if (b2 == 2) v = r8(F.A + h4);
    else if (b2 < 6) {
        if (b2 == 0) return r16(I + 6) == 0;
        v = r8((b2 == 3 ? F.A0 : F.B0) + h4);
    } else if (b2 > 8) {
        v = r8(call(vslot(F.V, b2 == 9 ? 0x58 : 0x28), fsp, F.V, 0, 0, 0, 1));
    } else {
        v = r8((b2 == 6 ? F.A8 : F.C0) + h4);
    }
    return (v & 1) == 0;
}

void Tick::run_program(uint64_t pc0, uint64_t fsp, uint64_t r50) {
    (void)r50;
    uint64_t pc = pc0;
    for (;;) {
        const uint64_t I = pc;
        const uint32_t op = r8(I);
        e.vm_ops++;
        const uint32_t idx = op - 1;
        const uint64_t pcp = fsp + 0x60;
        auto helper = [&](uint64_t fn) { e.helper_calls++; call(fn, fsp, pcp, 0, 0, 0, 1); };
        auto int_operands = [&](uint64_t& pa, uint64_t& pb) {
            pa = call(kOp1ee1f0, fsp, r8(I + 2), r16(I + 4), pcp, 0, 3);
            pb = call(kOp1ee310, fsp, r8(I + 3), r16(I + 6), pcp, fsp + 0xc4, 4);
        };
        if (idx <= 0x1c) {
            uint64_t pa = 0, pb = 0;
            switch (op) {
            case 1: return;
            case 2: op_move(I, fsp); break;
            case 3: helper(0x80f3cff0ull); break;
            case 4: {
                const uint8_t b2 = r8(I + 2);
                const uint16_t h4 = r16(I + 4);
                const uint64_t A = r64(fsp + 0x68), C0 = r64(fsp + 0x70), B8 = r64(fsp + 0x78), B0 = r64(fsp + 0x80), V = r64(fsp + 0xa8);
                uint64_t p;
                if (b2 == 2) p = A + h4;
                else if (b2 < 8) p = (b2 == 5 ? B0 : C0) + h4;
                else if (b2 == 8) p = B8 + h4;
                else p = call(vslot(V, 0x58), fsp, V, 0, 0, 0, 1);
                st8(p, r8(p) ^ 1);
                break;
            }
            case 5: helper(0x80773360ull); break;
            case 6: helper(0x80772d80ull); break;
            case 7: helper(0x80772050ull); break;
            case 8: helper(0x807727b0ull); break;
            case 9: {
                int_operands(pa, pb);
                const int32_t d = (int32_t)r32(pb), n = (int32_t)r32(pa);
                st32(pa, (uint32_t)arm_srem(n, d));
                break;
            }
            case 10: pa = call(kOp1ee1f0, fsp, r8(I + 2), r16(I + 4), pcp, 0, 3); st32(pa, r32(pa) + 1); break;
            case 11: pa = call(kOp1ee1f0, fsp, r8(I + 2), r16(I + 4), pcp, 0, 3); st32(pa, r32(pa) - 1); break;
            case 12: op_vscale(I, fsp); break;
            case 13: helper(0x837ee260ull); break;
            case 14: int_operands(pa, pb); st32(pa, r32(pa) << (r32(pb) & 31)); break;
            case 15: int_operands(pa, pb); st32(pa, (uint32_t)((int32_t)r32(pa) >> (r32(pb) & 31))); break;
            case 16: {
                const uint8_t s = r8(I + 1);
                if (s == 5) helper(0x80ca0790ull); else if (s == 4) helper(0x837ee680ull); else if (s == 3) helper(0x837ee5f0ull);
                break;
            }
            case 17: {
                const uint8_t s = r8(I + 1);
                if (s == 5) helper(0x80772460ull); else if (s == 4) helper(0x837ee7a0ull); else if (s == 3) helper(0x837ee710ull);
                break;
            }
            case 18: {
                const uint8_t s = r8(I + 1);
                if (s == 3) helper(0x80ad6140ull); else if (s == 4) helper(0x837ee830ull); else if (s == 5) helper(0x80772a30ull);
                break;
            }
            case 19: helper(0x837ee2e0ull); break;
            case 20: helper(0x80773740ull); break;
            case 21: helper(0x807700f0ull); break;
            case 22: int_operands(pa, pb); st32(pa, r32(pa) & r32(pb)); break;
            case 23: int_operands(pa, pb); st32(pa, r32(pa) ^ r32(pb)); break;
            case 24: int_operands(pa, pb); st32(pa, r32(pa) | r32(pb)); break;
            case 25: helper(0x800e40c0ull); break;
            case 26: helper(0x807722c0ull); break;
            case 27: op_call(I, fsp); break;
            case 28:
                if (op_cond(I, fsp)) fw64(fsp + 0x60, pc0 + (uint64_t)r16(I + 6) * 8 - 8);
                break;
            case 29: fw64(fsp + 0x60, pc0 + (uint64_t)r16(I + 6) * 8 - 8); break;
            default: break;
            }
        }
        pc = r64(fsp + 0x60) + 8;
        fw64(fsp + 0x60, pc);
    }
}

}   // namespace

}   // namespace hl::logic

extern "C" void hl_nodetick_run(hl_nodetick_env* e, uint64_t node, uint64_t rec, uint64_t sp) {
    hl::logic::Tick t{*e, rec};
    e->calls++;
    t.tick(node, sp);
}
