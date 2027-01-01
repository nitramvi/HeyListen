// Copyright (C) 2026 Sacrappy
// Additional terms under GNU GPL v3 section 7(b): see ADDITIONAL-TERMS.md

// HeyListen native engine (NATIVE batch 2, packet P06): the copy of a "bit set record" (guest function 0x80561a20).
//
// The record is 0x404 bytes: eight small-buffer bit sets in a row (stride 0x48), a tail of scalar fields and up to eight
// 0x30-byte entries with the same small-buffer idea. The function builds the copy of one record into another: it first
// writes a fixed pattern (zeros, a vtable pointer, the constant 7 at +0x248, -1 at +0x400), then copies the fields of the
// source over it. A set whose "inline" flag is set keeps its bits in a few bytes inside the record and its data pointer points
// there (to the DESTINATION's own bytes); otherwise the data pointer is copied as it is.
//
// The kernel computes the destination image and tells which byte runs the guest writes (the exact set, holes included:
// the guest leaves the last seven bytes of every slot and the last three of every entry alone). Nothing is stored here.
// Declines (returns non-zero, nothing to undo): the records overlap, an inline bit count would copy past its slot.
#ifndef HL_P06_CLONE_H
#define HL_P06_CLONE_H

#include <cstdint>
#include <cstring>
#include <initializer_list>

namespace hl::p06 {

struct CloneLayout {
    static constexpr uint32_t size = 0x404;       // bytes of the record the guest touches
    static constexpr uint32_t slots = 8;          // small-buffer sets, stride below
    static constexpr uint32_t slot_stride = 0x48;
    static constexpr uint32_t entries = 8;        // small-buffer entries at entry_base
    static constexpr uint32_t entry_base = 0x280;
    static constexpr uint32_t entry_stride = 0x30;
    static constexpr uint32_t inline_max_slot = 0x28;   // inline bytes of a slot (from +0x21 to the next slot's first byte)
};

// the byte runs {offset, length} the guest writes, in order of offset
struct CloneRun { uint32_t off, len; };
inline constexpr CloneRun kCloneRuns[] = {
    {0x000, 0x49}, {0x050, 0x41}, {0x098, 0x41}, {0x0e0, 0x41}, {0x128, 0x41}, {0x170, 0x41}, {0x1b8, 0x41}, {0x200, 0x41},
    {0x248, 0x2d}, {0x278, 4},    {0x280, 0x2d}, {0x2b0, 0x2d}, {0x2e0, 0x2d}, {0x310, 0x2d}, {0x340, 0x2d}, {0x370, 0x2d},
    {0x3a0, 0x2d}, {0x3d0, 0x2d}, {0x400, 4},
};
inline constexpr unsigned kCloneRunCount = sizeof(kCloneRuns) / sizeof(kCloneRuns[0]);

namespace detail {
template <class T> inline T rd(const uint8_t* p) { T v; std::memcpy(&v, p, sizeof v); return v; }
template <class T> inline void wr(uint8_t* p, T v) { std::memcpy(p, &v, sizeof v); }
}   // namespace detail

// src: host pointer to the source record (0x404 bytes readable; the inline bytes read are inside it). src_guest, dst_guest: the
// two records' guest addresses (the overlap test, and the inline data pointers). vtable: the constant the guest stores at +0.
// img: 0x404 bytes; only the runs above are meaningful afterwards. Returns 0 answered, 1 overlap, 2 an inline length too long.
inline int clone_build(const uint8_t* src, uint64_t src_guest, uint64_t dst_guest, uint64_t vtable, uint8_t* img) {
    using namespace detail;
    using L = CloneLayout;
    const uint64_t d = src_guest > dst_guest ? src_guest - dst_guest : dst_guest - src_guest;
    if (d < L::size + 0x10) return 1;
    // validate every inline length first (a decline writes nothing)
    uint32_t len[L::slots];
    for (uint32_t k = 0; k < L::slots; k++) {
        const uint32_t b = k * L::slot_stride;
        const uint8_t flag = src[b + 0x20];
        const bool inl = k == 0 ? flag == 1 : (flag & 1) != 0;
        len[k] = 0;
        if (!inl) continue;
        // the guest loads the +0x10, +0x14 and +0x18 words in that order into one register and uses the LAST one it loaded into it:
        // the bit count at +0x14 (not +0x10) sets the copied length. 32-bit arithmetic: a count near 2^32 wraps to a small length.
        len[k] = ((rd<uint32_t>(src + b + 0x14) + 7u) >> 3) + 1u;
        if (len[k] > L::inline_max_slot) return 2;
    }
    std::memset(img, 0, L::size);
    wr<uint64_t>(img, vtable);
    for (uint32_t k = 0; k < L::slots; k++) {
        const uint32_t b = k * L::slot_stride;
        img[b + 0x20] = src[b + 0x20];
        for (uint32_t f : {0x10u, 0x14u, 0x18u, 0x1cu}) wr<uint32_t>(img + b + f, rd<uint32_t>(src + b + f));
        if (len[k]) {
            std::memcpy(img + b + 0x21, src + b + 0x21, len[k]);
            wr<uint64_t>(img + b + 8, dst_guest + b + 0x21);
        } else {
            wr<uint64_t>(img + b + 8, rd<uint64_t>(src + b + 8));
        }
    }
    wr<uint32_t>(img + 0x248, 7);
    for (uint32_t a : {0x24cu, 0x258u, 0x264u}) {   // three 12-byte fields: 8 then 4 bytes
        wr<uint64_t>(img + a, rd<uint64_t>(src + a));
        wr<uint32_t>(img + a + 8, rd<uint32_t>(src + a + 8));
    }
    wr<uint32_t>(img + 0x270, rd<uint32_t>(src + 0x270));
    img[0x274] = src[0x274];
    wr<uint32_t>(img + 0x278, rd<uint32_t>(src + 0x278));
    const int32_t count = rd<int32_t>(src + 0x400);
    wr<int32_t>(img + 0x400, count);
    if (count >= 0) {
        // entries 0..count (count + 1 of them); an index of 8 or more goes to entry 0 again: the same bytes, so nothing to redo
        const uint32_t n = count >= (int32_t)L::entries ? L::entries : (uint32_t)count + 1;
        for (uint32_t i = 0; i < n; i++) {
            const uint32_t e = L::entry_base + i * L::entry_stride;
            wr<uint32_t>(img + e, rd<uint32_t>(src + e));
            wr<uint32_t>(img + e + 4, rd<uint32_t>(src + e + 4));
            img[e + 0x10] = src[e + 0x10];
            if (src[e + 0x10] == 1) {
                std::memcpy(img + e + 0x11, src + e + 0x11, 0x1c);
                wr<uint64_t>(img + e + 8, dst_guest + e + 0x11);
            } else {
                wr<uint64_t>(img + e + 8, rd<uint64_t>(src + e + 8));
            }
        }
    }
    return 0;
}

}   // namespace hl::p06

#endif
