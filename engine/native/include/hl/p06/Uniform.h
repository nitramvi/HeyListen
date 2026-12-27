// Copyright (C) 2026 Sacrappy
// Additional terms under GNU GPL v3 section 7(b): see ADDITIONAL-TERMS.md

// HeyListen native engine (NATIVE batch 2, packet P06): the reset of a uniform-block collection (guest function 0x80364ee0).
//
// The object ("collection") holds three arrays of binding records, a table of 44 shared handles and a few flags. The call, given
// a slot index (-1 = none), (1) resets the header and refills the 44 handles from a table of indices into a global handle
// array, (2) clears 44 words and the optional scratch block, (3) when the index is not -1, walks the three arrays: the big
// 0x480-byte records get their slot index stamped, their buffer address computed (offset aligned to 256, scaled by the slot,
// plus the arena base) and four blocks of constants written into the buffer; the small 0xc8-byte records get an address the
// same way; the 0x18-byte records get the slot index.
//
// Every record's buffer address is computed through an object method (slot 5 of its method table) that the common class
// implements as "return 256". The kernel only handles the case where that method is the common one for every record (read
// from a method-table slot, compared with the pointer at `impl_slot`); any other class declines before the first store.
//
// Memory is reached through Env (guest address -> host pointer, a store sink, a translated memset), so a test can run it on a
// fake guest. The kernel reads live memory between its own stores, in the guest's order of operations.
#ifndef HL_P06_UNIFORM_H
#define HL_P06_UNIFORM_H

#include <cstdint>
#include <cstring>

namespace hl::p06 {

struct Env {
    void* user;
    uint8_t* (*ptr)(void* user, uint64_t guest);                           // host pointer of a guest address
    void (*store)(void* user, uint64_t guest, const void* p, uint32_t n);        // a guest store (logged while replayed)
    void (*zero_block)(void* user, uint64_t guest, uint32_t n);                  // the guest's memset(guest, 0, n), translated
};

// guest addresses the function reads its constants from (the integrator's host file names them; a test points them at a fake)
struct UniformAddrs {
    uint64_t handle_root;    // pointer to a pointer to the handle array's owner; the handles start 8 bytes in
    uint64_t index_table;    // 44 signed 32-bit indices into the handle array
    uint64_t impl_slot;      // the common alignment method's address
    uint64_t block_slot;     // pointer to the 0x30 bytes of constants written at the start of each record's last block
};

enum class UniformWhy : int { ok = 0, count = 1, method = 2, buffer = 3 };

namespace uniform_detail {
struct M {
    const Env& e;
    template <class T> T rd(uint64_t g) const { T v; std::memcpy(&v, e.ptr(e.user, g), sizeof v); return v; }
    template <class T> void wr(uint64_t g, T v) const { e.store(e.user, g, &v, sizeof v); }
    void put(uint64_t g, const void* p, uint32_t n) const { e.store(e.user, g, p, n); }
};
constexpr uint32_t kAlign = 0x100;   // what the common method returns
// the address of a binding's data: base + align(offset) * (slot * unit) + arena (32-bit arithmetic for the product, as the guest)
inline uint64_t binding_address(uint64_t base, uint32_t offset, uint32_t slot, uint32_t unit, uint64_t arena) {
    const uint32_t aligned = (offset + kAlign - 1u) & (0u - kAlign);
    const uint32_t scale = slot * unit;
    return base + (uint64_t)aligned * (uint64_t)scale + arena;
}
// the arena a record points to: through two optional links
inline uint64_t arena_of(const M& m, uint64_t link) {
    if (!link) return 0;
    link = m.rd<uint64_t>(link + 0x10);
    if (!link) return 0;
    return m.rd<uint64_t>(link + 0x100);
}
}   // namespace uniform_detail

inline UniformWhy uniform_reset(const Env& env, const UniformAddrs& ad, uint64_t self, int32_t slot_index) {
    using namespace uniform_detail;
    const M m{env};
    constexpr uint64_t kBig = 0x480, kSmall = 0xc8, kTiny = 0x18;
    const uint64_t method = m.rd<uint64_t>(ad.impl_slot);
    const int32_t nBig = m.rd<int32_t>(self + 0x10), nSmall = m.rd<int32_t>(self + 0x590), nTiny = m.rd<int32_t>(self + 0x448);
    const uint64_t bigs = m.rd<uint64_t>(self + 0x18), smalls = m.rd<uint64_t>(self + 0x598);
    const uint32_t unit = (uint32_t)slot_index & 0xfu;

    // ---- the read-only pass: every decline is decided here ----
    if (slot_index != -1) {
        if (nBig < 0 || nSmall < 0 || nTiny < 0) return UniformWhy::count;
        for (int64_t i = 0; i < nBig; i++) {
            const uint64_t r = bigs + (uint64_t)i * kBig;
            const uint64_t table = m.rd<uint64_t>(r + 0x3e0);
            if (m.rd<uint64_t>(table + 0x28) != method) return UniformWhy::method;
            if (!arena_of(m, m.rd<uint64_t>(r + 0x418))) return UniformWhy::buffer;
        }
        for (int64_t i = 0; i < nSmall; i++) {
            const uint64_t r = smalls + (uint64_t)i * kSmall;
            const uint64_t table = m.rd<uint64_t>(r);
            if (m.rd<uint64_t>(table + 0x28) != method) return UniformWhy::method;
        }
    }

    // ---- header, handles, flags ----
    m.wr<uint8_t>(self + 0xa, 0);
    m.wr<uint16_t>(self + 0xc, 0);
    const uint8_t zero16[16] = {};
    m.put(self + 0x520, zero16, 16);
    {
        const uint64_t handles = m.rd<uint64_t>(m.rd<uint64_t>(ad.handle_root)) + 8;
        uint64_t vals[44];
        for (uint32_t j = 0; j < 44; j++) {
            const int32_t at = m.rd<int32_t>(ad.index_table + 4u * j);
            vals[j] = m.rd<uint64_t>(handles + (uint64_t)(int64_t)at * 8);
        }
        m.put(self + 0x20, vals, sizeof vals);
        for (uint32_t j = 0; j < 44; j++) {   // the flag byte gains bit 0 (its old value is read now)
            const uint64_t g = self + 0x188 + 0x10u * j;
            m.wr<uint8_t>(g, (uint8_t)(m.rd<uint8_t>(g) | 1u));
        }
    }
    const uint64_t scratch = m.rd<uint64_t>(self + 0x5e8);
    for (uint32_t k = 0; k < 44; k++) m.wr<uint64_t>(self + 0x180 + 0x10u * k, 0);
    if (scratch) env.zero_block(env.user, scratch, 0xa8);
    m.wr<uint8_t>(self + 0xe, 0xff);
    if (slot_index == -1) return UniformWhy::ok;

    // ---- the slot's constants ----
    const uint8_t sel = m.rd<uint8_t>(self + 8) & 3u;
    float onehot[4];
    for (uint32_t k = 0; k < 4; k++) onehot[k] = k == sel ? 1.0f : 0.0f;
    const uint8_t tagLow = m.rd<uint8_t>(self + 8);
    const uint8_t stampBits = (uint8_t)((uint32_t)slot_index << 4);
    uint8_t block[0x160];   // the last block: 0x30 bytes copied from the global table, then (0, 1.0f-pair) rows
    if (nBig > 0) {
        const uint64_t t = m.rd<uint64_t>(ad.block_slot);
        std::memset(block, 0, sizeof block);
        std::memcpy(block + 0x10, env.ptr(env.user, t), 0x30);
        const uint64_t row = 0x3f80000000000000ull;
        for (uint32_t o = 0x40; o < 0x150; o += 0x10) std::memcpy(block + o + 8, &row, 8);
    }
    for (int64_t i = 0; i < nBig; i++) {
        const uint64_t r = bigs + (uint64_t)i * kBig;
        const uint8_t a = m.rd<uint8_t>(r + 0x42a), b = m.rd<uint8_t>(r + 0x46a);
        const uint16_t units16 = m.rd<uint16_t>(r + 0x428);
        const uint32_t offset = m.rd<uint32_t>(r + 0x420);
        m.wr<uint8_t>(r + 0x42a, (uint8_t)((a & 0xfu) | stampBits));
        m.wr<uint8_t>(r + 0x46a, (uint8_t)(b & 0xfeu));
        const uint64_t dest = binding_address(m.rd<uint64_t>(r + 0x400), offset, unit, units16, arena_of(m, m.rd<uint64_t>(r + 0x418)));
        m.wr<uint64_t>(r + 0x3f8, dest);
        const uint64_t owner = m.rd<uint64_t>(r + 0x3f0);
        const uint64_t layout = m.rd<uint64_t>(owner);
        m.wr<uint64_t>(dest + m.rd<uint32_t>(layout + 0xac), ((uint64_t)i << 32) + tagLow);
        m.put(dest + m.rd<uint32_t>(layout + 0xc4), onehot, 16);
        uint8_t k[0x60];
        const uint64_t w0 = 0x100000001ull, w1 = 0x100000000ull;
        std::memset(k, 0, sizeof k);
        std::memcpy(k + 0x00, &w0, 8);
        std::memcpy(k + 0x10, &w1, 8);
        const uint32_t one = 1;
        std::memcpy(k + 0x18, &one, 4);
        const uint32_t tenth = 0x3dcccccdu;
        std::memcpy(k + 0x38, &tenth, 4);   // a 64-bit store of 0.1f's bits: the high word is zero
        const uint64_t ones = 0x3f8000003f800000ull, c50 = 0x3f800000461c4000ull, c58 = 0x3f800000447a0000ull;
        std::memcpy(k + 0x40, &ones, 8);
        std::memcpy(k + 0x48, &w0, 8);
        std::memcpy(k + 0x50, &c50, 8);
        std::memcpy(k + 0x58, &c58, 8);
        m.put(dest + m.rd<uint32_t>(layout + 0x100), k, sizeof k);
        m.put(dest + m.rd<uint32_t>(layout + 0xe8), block, sizeof block);
    }
    for (int64_t i = 0; i < nSmall; i++) {
        const uint64_t r = smalls + (uint64_t)i * kSmall;
        const uint8_t a = m.rd<uint8_t>(r + 0x4a);
        const uint16_t units16 = m.rd<uint16_t>(r + 0x48);
        const uint32_t offset = m.rd<uint32_t>(r + 0x40);
        m.wr<uint64_t>(r + 0x88, 0xffffffffull);
        m.wr<uint8_t>(r + 0x4a, (uint8_t)((a & 0xfu) | stampBits));
        const uint64_t arena = arena_of(m, m.rd<uint64_t>(r + 0x38));
        const uint64_t dest = arena ? binding_address(m.rd<uint64_t>(r + 0x20), offset, unit, units16, arena) : 0;
        m.wr<uint64_t>(r + 0x18, dest);
        m.wr<uint32_t>(r + 0xc0, 0);
    }
    if (nTiny) {
        const uint64_t recs = m.rd<uint64_t>(self + 0x450);
        for (int64_t i = 0; i < nTiny; i++) {
            const uint8_t pair[2] = {(uint8_t)slot_index, 0};
            m.put(recs + (uint64_t)i * kTiny + 0x10, pair, 2);
        }
    }
    return UniformWhy::ok;
}

}   // namespace hl::p06

#endif
