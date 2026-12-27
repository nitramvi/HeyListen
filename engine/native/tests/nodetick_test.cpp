// Copyright (C) 2026 Sacrappy
// Additional terms under GNU GPL v3 section 7(b): see ADDITIONAL-TERMS.md

// HeyListen native engine: the node tick (hl/logic/NodeTick.h, src/logic/NodeTick.cpp) with no game: a synthetic guest memory
// window and callbacks that stand for the translated callees. The arithmetic pieces (an Arm float product with its flags, the
// divide and the remainder with no trap) are checked against a plain reference; the walk is checked on small trees: the
// order of the calls, the stamps, the counters, the flags it leaves, and that a stored byte is a byte the guest stores.
// The proof against the guest is the write-log replay (host/hl_b2g2.c).
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <vector>

#include "hl/c/hl_nodetick.h"
#include "hl/logic/NodeTick.h"

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#define CHECK(cond) do { if (!(cond)) { std::fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); std::exit(1); } } while (0)

namespace {

constexpr uint64_t kBase = 0x84c00000ull;
std::vector<uint8_t> buf(0x100000);
uint8_t* window() { return reinterpret_cast<uint8_t*>(reinterpret_cast<uintptr_t>(buf.data()) - kBase); }
uint8_t* P(uint64_t a) { return window() + a; }
void w8(uint64_t a, uint8_t v) { *P(a) = v; }
void w16(uint64_t a, uint16_t v) { std::memcpy(P(a), &v, 2); }
void w32(uint64_t a, uint32_t v) { std::memcpy(P(a), &v, 4); }
void w64(uint64_t a, uint64_t v) { std::memcpy(P(a), &v, 8); }
uint32_t g32(uint64_t a) { uint32_t v; std::memcpy(&v, P(a), 4); return v; }

struct Call { uint64_t fn, a0, a1, a2, a3; };
std::vector<Call> calls;
std::function<uint64_t(const Call&)> behaviour;
unsigned stores;

uint64_t on_call(void*, uint64_t fn, uint64_t, const uint64_t* a, unsigned n) {
    Call c{fn, n > 0 ? a[0] : 0, n > 1 ? a[1] : 0, n > 2 ? a[2] : 0, n > 3 ? a[3] : 0};
    calls.push_back(c);
    return behaviour ? behaviour(c) : 0;
}
void on_store(void*, uint64_t a, const void* p, unsigned n) {
    std::memcpy(P(a), p, n);
    stores++;
}

hl_nodetick_env make_env() {
    hl_nodetick_env e{};
    e.mem = window();
    e.call = on_call;
    e.store = on_store;
    return e;
}

// the layout the tick walks (the guest's field offsets)
constexpr uint64_t G = 0x84c10000, H = 0x84c10100, T = 0x84c10200, RECS = 0x84c10300, LINKS = 0x84c10400, ARR = 0x84c10500, NODES = 0x84c10600,
                   REC = 0x84c10700, W = 0x84c10800, VT = 0x84c11000, NODE = 0x84c12000, CH0 = 0x84c12400, CH1 = 0x84c12800;
constexpr uint64_t FN_UPDATE = 0x80001000ull, FN_B0 = 0x80002000ull, FN_50 = 0x80003000ull, FN_B8 = 0x80004000ull, FN_40 = 0x80005000ull;

void reset() {
    std::memset(buf.data(), 0, buf.size());
    calls.clear();
    behaviour = nullptr;
    stores = 0;
    // the constants the guest keeps in its data (function addresses it compares against)
    w64(0x84c9db00ull, FN_40);
    w64(0x84c9da00ull, FN_B0);
    w64(0x84c9d9d8ull, FN_50);
    w64(0x84c9da08ull, FN_B8);
    w64(0x84ca3790ull, 0x80006000ull);
    w64(0x84cb7b40ull, 0x80006100ull);
    w64(0x84cb7b28ull, 0x80006200ull);
    w64(0x84cb7ae0ull, 0x80006300ull);
    w64(0x84c9d9e8ull, 0x80006400ull);
    // the graph
    w64(G + 8, H);
    w64(H + 0x40, 0);
    w64(G + 0x10, T);
    w64(T + 0x48, RECS);
    w64(T + 0x38, LINKS);
    w64(G + 0x28, 4);
    w32(G + 0x28, 4);
    w64(G + 0x30, ARR);
    w32(G + 0xd0, 7);
    w32(G + 0x60, 4);
    w64(G + 0x68, NODES);
    w64(REC, W);
    w64(W, 0);
    // the vtable of every node
    w64(VT + 0x40, FN_UPDATE);
    w64(VT + 0xb0, FN_B0);
    w64(VT + 0x50, FN_50);
    w64(VT + 0xb8, FN_B8);
}

void make_node(uint64_t n, uint32_t flags, uint8_t b1f, uint8_t link = 0xff) {
    w64(n, VT);
    w64(n + 8, G);
    w32(n + 0x18, flags);
    w8(n + 0x1f, b1f);
    w8(n + 0x1e, link);
}

uint32_t refmul(uint32_t a, uint32_t b) { return std::bit_cast<uint32_t>(std::bit_cast<float>(a) * std::bit_cast<float>(b)); }

void test_arith() {
    using namespace hl::logic;
    uint32_t fl = 0;
    // an ordinary product: the float's own, no flag but maybe inexact
    for (uint32_t i = 0; i < 20000; i++) {
        const uint32_t a = std::bit_cast<uint32_t>(1.0f + (float)(i % 977) * 0.0137f), b = std::bit_cast<uint32_t>(-3.0f + (float)(i % 313) * 0.071f);
        fl = 0;
        CHECK(fmul32(a, b, false, &fl) == refmul(a, b));
        CHECK(fl == 0 || fl == kFpsrIxc);
        fl = 0;
        CHECK(fmul32(a, b, true, &fl) == refmul(a, b));
    }
    fl = 0;
    CHECK(fmul32(0x3fc00000u, 0x40000000u, false, &fl) == 0x40400000u && fl == 0);   // 1.5 * 2 = 3, exact
    // NaN: the first signalling operand, else the first quiet one, quieted
    fl = 0;
    CHECK(fmul32(0x7fc00001u, 0x7fa00002u, false, &fl) == 0x7fe00002u && fl == kFpsrIoc);   // the signalling one wins, quieted
    fl = 0;
    CHECK(fmul32(0x7fc00001u, 0x7fc00002u, false, &fl) == 0x7fc00001u && fl == 0);
    fl = 0;
    CHECK(fmul32(0x7f800000u, 0x00000000u, false, &fl) == 0x7fc00000u && fl == kFpsrIoc);   // inf * 0
    fl = 0;
    CHECK(fmul32(0x7f800000u, 0xc0000000u, false, &fl) == 0xff800000u && fl == 0);   // inf * -2
    // overflow
    fl = 0;
    CHECK(fmul32(0x7f000000u, 0x7f000000u, false, &fl) == 0x7f800000u && fl == (kFpsrOfc | kFpsrIxc));
    // subnormal operand: used as it is without FZ, flushed (IDC) with it
    fl = 0;
    CHECK(fmul32(0x00000001u, 0x3f800000u, false, &fl) == 0x00000001u && fl == 0);
    fl = 0;
    CHECK(fmul32(0x00000001u, 0x3f800000u, true, &fl) == 0u && fl == kFpsrIdc);
    // a subnormal result: flushed under FZ (UFC), kept without it when it is exact
    fl = 0;
    CHECK(fmul32(0x00800000u, 0x3f000000u, true, &fl) == 0u && fl == kFpsrUfc);
    fl = 0;
    CHECK(fmul32(0x00800000u, 0x3f000000u, false, &fl) == 0x00400000u && fl == 0);
    // the remainder: Arm's sdiv gives 0 for a division by zero, and INT_MIN for INT_MIN / -1
    CHECK(arm_srem(7, 0) == 7);
    CHECK(arm_srem(-7, 0) == -7);
    CHECK(arm_srem(7, 3) == 1 && arm_srem(-7, 3) == -1 && arm_srem(7, -3) == 1);
    CHECK(arm_srem(INT32_MIN, -1) == 0 && arm_srem(5, -1) == 0);
    CHECK(arm_srem(INT32_MIN, 3) == (int32_t)(INT32_MIN % 3));
}

void test_leaf() {   // a node with nothing to do but its own update
    reset();
    make_node(NODE, 0x00, 0x20);
    behaviour = [](const Call&) { return 0ull; };
    hl_nodetick_env e = make_env();
    hl_nodetick_run(&e, NODE, REC, 0x84cf0000ull);
    CHECK(calls.size() == 1 && calls[0].fn == FN_UPDATE && calls[0].a0 == NODE && calls[0].a1 == REC);
    CHECK(g32(W + 8) == 1);               // the counter the record keeps
    CHECK(g32(NODE + 0x18) == 0x2 && stores > 0);       // the node is marked done
    CHECK(e.nodes == 1);
    // a node whose first flag byte has bit 0 does nothing at all
    reset();
    make_node(NODE, 0x00, 0x21);
    e = make_env();
    hl_nodetick_run(&e, NODE, REC, 0x84cf0000ull);
    CHECK(calls.empty() && g32(W + 8) == 0 && g32(NODE + 0x18) == 0);
}

void test_default_update_redirect() {   // vtable +0x40 equal to the known default: +0xf0 is called instead
    reset();
    w64(VT + 0x40, FN_40);
    w64(VT + 0xf0, FN_UPDATE);
    make_node(NODE, 0x00, 0x20);
    hl_nodetick_env e = make_env();
    hl_nodetick_run(&e, NODE, REC, 0x84cf0000ull);
    CHECK(calls.size() == 1 && calls[0].fn == FN_UPDATE);
}

void test_repeat() {   // flag 4 set by the update: the loop runs again, the counter counts both
    reset();
    make_node(NODE, 0x00, 0x20);
    int n = 0;
    behaviour = [&](const Call& c) {
        if (c.fn == FN_UPDATE && n++ == 0) w32(NODE + 0x18, g32(NODE + 0x18) | 0x10);
        return 0ull;
    };
    hl_nodetick_env e = make_env();
    hl_nodetick_run(&e, NODE, REC, 0x84cf0000ull);
    CHECK(calls.size() == 2 && g32(W + 8) == 2);
    CHECK(g32(NODE + 0x18) == 0x2);
}

void test_virtuals_when_not_default() {   // the state virtuals of the guest (+0xb0, +0x50) are called unless they are the known defaults
    reset();
    w64(VT + 0xb0, 0x80009000ull);
    w64(VT + 0x50, 0x80009100ull);
    make_node(NODE, 0x00, 0x00);   // no 0x20 in the high byte: the block runs; no link (0xff)
    hl_nodetick_env e = make_env();
    hl_nodetick_run(&e, NODE, REC, 0x84cf0000ull);
    CHECK(calls.size() == 3);
    CHECK(calls[0].fn == FN_UPDATE);
    CHECK(calls[1].fn == 0x80009000ull && calls[1].a0 == NODE);
    CHECK(calls[2].fn == 0x80009100ull && calls[2].a0 == NODE && calls[2].a1 == REC);
}

void test_children() {   // flag 7: the children, once a frame (their stamp), before the node's own update
    reset();
    make_node(NODE, 0x80, 0x20);
    make_node(CH0, 0x00, 0x20);
    make_node(CH1, 0x00, 0x20);
    w16(NODE + 0x1c, 1);                     // the node's record: RECS + 1 * 0x3c
    w64(T + 0x10, 0x84c10900ull);
    w16(RECS + 0x3c + 0x24, 0);              // the first link of its children
    w16(RECS + 0x3c + 0x26, 2);              // two of them
    w16(LINKS + 0, 0);                       // (the entries are 4 bytes: a 16-bit id first)
    w16(LINKS + 4, 1);
    w64(ARR + 0 * 0x18, CH0);
    w64(ARR + 1 * 0x18, CH1);
    hl_nodetick_env e = make_env();
    hl_nodetick_run(&e, NODE, REC, 0x84cf0000ull);
    CHECK(calls.size() == 3);
    CHECK(calls[0].fn == FN_UPDATE && calls[0].a0 == CH0);
    CHECK(calls[1].fn == FN_UPDATE && calls[1].a0 == CH1);
    CHECK(calls[2].fn == FN_UPDATE && calls[2].a0 == NODE);
    CHECK(g32(ARR + 0xc) == 7 && g32(ARR + 0x18 + 0xc) == 7);   // stamped
    // a second walk the same frame: the children are not visited again
    calls.clear();
    w32(NODE + 0x18, 0x80);
    hl_nodetick_run(&e, NODE, REC, 0x84cf0000ull);
    CHECK(calls.size() == 1 && calls[0].a0 == NODE);
}

void test_program() {   // flag 10: the byte-code of the components: an increment, a conditional jump over one, the end
    reset();
    make_node(NODE, 0x400, 0x20);
    constexpr uint64_t OWNER = 0x84c13000, LIST = 0x84c13100, COMP = 0x84c13200, R50 = 0x84c13400, OWNVT = 0x84c13800, DATA = 0x84c13a00;
    w64(NODE + 0x10, OWNER);
    w64(OWNER, OWNVT);
    w64(OWNVT + 0x58, 0x8058fe30ull);        // the known accessor: the list is at +0x18
    w64(OWNER + 0x18, LIST);
    w64(VT + 0xc8, 0x80770ac0ull);
    w32(LIST, 1);
    w64(LIST + 8, LIST + 0x40);
    w64(LIST + 0x40, COMP);
    w64(G + 0x10, T);
    w64(T + 0x50, R50);
    w32(R50 + 0x18, 0x100);                  // the table of programs: at R50 + 0x100: count 1, entries of 0x1c bytes
    w32(R50 + 0x100, 1);
    w32(R50 + 0x1c, 0x200);                  // the instruction table at R50 + 0x200: count, then 8 bytes each
    w32(R50 + 0x200, 8);
    w32(COMP + 0x28, 0);                     // the component's program number 0
    w32(R50 + 0x100 + 0xc, 0);               // its first instruction (index 0)
    w64(COMP + 0x10, 0x84c13c00ull);
    const uint64_t PC0 = R50 + 0x200 + 4;
    auto ins = [&](int i, uint8_t op, uint8_t b1, uint8_t b2, uint8_t b3, uint16_t h4, uint16_t h6) {
        w8(PC0 + 8 * i, op); w8(PC0 + 8 * i + 1, b1); w8(PC0 + 8 * i + 2, b2); w8(PC0 + 8 * i + 3, b3);
        w16(PC0 + 8 * i + 4, h4); w16(PC0 + 8 * i + 6, h6);
    };
    ins(0, 10, 0, 0, 0, 0, 0);               // inc (the operand helper answers a pointer)
    ins(1, 29, 0, 0, 0, 0, 3);               // jump to instruction 3
    ins(2, 10, 0, 0, 0, 0, 0);               // (skipped)
    ins(3, 10, 0, 0, 0, 0, 0);               // (the jump target)
    ins(4, 1, 0, 0, 0, 0, 0);                // end
    w32(DATA, 41);
    behaviour = [&](const Call& c) -> uint64_t {
        if (c.fn == 0x837ee1f0ull) return DATA;   // the operand helper: the counter
        return 0;
    };
    hl_nodetick_env e = make_env();
    hl_nodetick_run(&e, NODE, REC, 0x84cf0000ull);
    CHECK(g32(DATA) == 43);   // instructions 0 and 3 ran, 2 did not
    CHECK(e.vm_ops == 4);     // inc, jump, inc, end
}

}   // namespace

int main() {
    test_arith();
    test_leaf();
    test_default_update_redirect();
    test_repeat();
    test_virtuals_when_not_default();
    test_children();
    test_program();
    std::printf("nodetick_test: ok\n");
    return 0;
}
