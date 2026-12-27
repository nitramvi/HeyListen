// Copyright (C) 2026 Sacrappy
// Additional terms under GNU GPL v3 section 7(b): see ADDITIONAL-TERMS.md

// HeyListen native engine: the key-ordered tree descent driver (hl/physics/KeyWalk.h).
#include "hl/physics/KeyWalk.h"

#include <cstring>

namespace hl::physics {
namespace {

// guest layout used here (offsets in bytes)
constexpr uint64_t kWalkerShift = 0x1c;       // u8: key shift of the walker
constexpr uint64_t kCurState = 0x00;          // u64: the state block pointer of the cursor
constexpr uint64_t kCurVec = 0x10;            // 16 bytes
constexpr uint64_t kCurFilter = 0x20;         // u8: acceptance callbacks apply
constexpr uint64_t kCurKey = 0x24;            // u32: the key of the round
constexpr uint64_t kCurPos = 0x28;            // u32: left-aligned position
constexpr uint64_t kCurLast = 0x2c;           // u32: the key the position was last set from
constexpr uint64_t kCurLevel = 0x30;          // u32
constexpr uint64_t kCurMask = 0x34;           // u32: prefix mask
constexpr uint64_t kStBlock = 0x00, kStBlockLen = 0x50;
constexpr uint64_t kStEntries = 0x50, kStEntrySize = 0x18;   // entry: +0 u16, +4 u32, +8 node, +0x10 walker
constexpr uint64_t kStDepth = 0x110;          // i32
constexpr uint64_t kStHalf = 0x118;           // u16
constexpr uint64_t kStFlags = 0x11c;          // u32
constexpr uint64_t kStNode = 0x128;           // u64: the node found by the refresh
constexpr uint64_t kStLevel = 0x990;          // u32
constexpr uint64_t kNodeClass = 0x18, kNodeType = 0x19, kNodeLeafFlag = 0x1c;
constexpr uint64_t kSlotDescend = 0xf8, kSlotAccept = 0x128;
constexpr uint32_t kEnd = 0xffffffffu;

struct Mem {
    const KeyWalkIO& io;
    template <class T> T rd(uint64_t a) const { T v; std::memcpy(&v, io.mem + a, sizeof v); return v; }
    template <class T> void wr(uint64_t a, T v) const { io.store(io.user, a, &v, sizeof v); }
};

inline uint32_t shl(uint32_t v, uint32_t n) { return v << (n & 31u); }   // Arm: the shift count is taken modulo 32
inline uint32_t shr(uint32_t v, uint32_t n) { return v >> (n & 31u); }

}   // namespace

void key_walk(const KeyWalkIO& io, uint64_t table_cell, uint64_t walker, uint64_t cursor, uint64_t source) {
    const Mem m{io};
    const uint64_t st0 = m.rd<uint64_t>(cursor + kCurState);
    // the frame to put back after each descent
    uint8_t block[kStBlockLen];
    std::memcpy(block, io.mem + st0 + kStBlock, kStBlockLen);
    uint8_t vec[16];
    std::memcpy(vec, io.mem + cursor + kCurVec, 16);
    const uint32_t saved_level = m.rd<uint32_t>(st0 + kStLevel);
    const uint32_t saved_depth = m.rd<uint32_t>(st0 + kStDepth);
    const uint32_t saved_flags = m.rd<uint32_t>(st0 + kStFlags);

    auto slot = [&](uint64_t node, uint64_t off) {
        return m.rd<uint64_t>(m.rd<uint64_t>(table_cell) + (uint64_t(m.rd<uint8_t>(node + kNodeClass)) << 9) + off);
    };
    // pull the next key from the source; true while the walk goes on (a key under the cursor's prefix)
    auto pull = [&]() -> bool {
        const uint64_t fn = m.rd<uint64_t>(m.rd<uint64_t>(source));
        const uint32_t key = io.next_key(io.user, fn, source);
        m.wr<uint32_t>(cursor + kCurKey, key);
        if (key == kEnd) return false;
        if ((m.rd<uint32_t>(cursor + kCurLast) ^ key) & m.rd<uint32_t>(cursor + kCurMask)) return false;
        m.wr<uint32_t>(cursor + kCurLast, key);
        m.wr<uint32_t>(cursor + kCurPos, shl(key, m.rd<uint32_t>(cursor + kCurLevel)));
        return true;
    };
    // put the saved frame back and flag it
    auto restore = [&]() {
        const uint64_t st = m.rd<uint64_t>(cursor + kCurState);
        io.store(io.user, st + kStBlock, block, kStBlockLen);
        io.store(io.user, cursor + kCurVec, vec, 16);
        m.wr<uint32_t>(st + kStDepth, saved_depth);
        m.wr<uint32_t>(st + kStLevel, saved_level);
        m.wr<uint32_t>(st + kStFlags, saved_flags);
        const uint64_t st2 = m.rd<uint64_t>(cursor + kCurState);
        m.wr<uint32_t>(st2 + kStFlags, m.rd<uint32_t>(st2 + kStFlags) | 2u);
    };

    for (;;) {
        // remaining span: (pos | ~(-1 << level)) + 1, scaled by the walker's shift
        const uint32_t room = shl((m.rd<uint32_t>(cursor + kCurPos) | ~shl(0xffffffffu, m.rd<uint32_t>(cursor + kCurLevel))) + 1u, m.rd<uint8_t>(walker + kWalkerShift));
        io.refresh(io.user, walker, cursor);
        uint64_t st = m.rd<uint64_t>(cursor + kCurState);
        bool enter = false;
        uint64_t node = 0;
        if (room) {
            node = m.rd<uint64_t>(st + kStNode);
            if (m.rd<uint8_t>(node + kNodeType) == 2) {
                enter = true;
            } else if (m.rd<uint8_t>(cursor + kCurFilter)) {
                const uint64_t fn = slot(node, kSlotAccept);
                if (fn) enter = io.accepts(io.user, fn, node, st) != 0;
                else enter = m.rd<uint8_t>(node + kNodeLeafFlag) != 0;
                st = m.rd<uint64_t>(cursor + kCurState);   // the callback may have moved the state block
            }
        }
        if (!enter) {
            if (!pull()) return;
            restore();
            continue;
        }
        // enter the node: push a stack entry, advance the level, run the class's descend callback
        const int32_t depth = m.rd<int32_t>(st + kStDepth);
        const uint64_t entry = st + int64_t(depth) * int64_t(kStEntrySize);
        m.wr<int32_t>(st + kStDepth, depth + 1);
        const uint64_t st_b = m.rd<uint64_t>(cursor + kCurState);
        m.wr<uint16_t>(entry + kStEntries + 0x00, m.rd<uint16_t>(st_b + kStHalf));
        m.wr<uint64_t>(entry + kStEntries + 0x10, walker);
        m.wr<uint64_t>(entry + kStEntries + 0x08, node);
        m.wr<uint32_t>(entry + kStEntries + 0x04, shr(m.rd<uint32_t>(cursor + kCurPos), 0u - uint32_t(m.rd<uint8_t>(walker + kWalkerShift))));
        const uint32_t level = m.rd<uint32_t>(cursor + kCurLevel), mask = m.rd<uint32_t>(cursor + kCurMask);
        const uint32_t level2 = level + m.rd<uint8_t>(walker + kWalkerShift);
        m.wr<uint32_t>(cursor + kCurLevel, level2);
        m.wr<uint32_t>(m.rd<uint64_t>(cursor + kCurState) + kStLevel, level2);
        m.wr<uint32_t>(cursor + kCurMask, shl(0xffffffffu, 0u - level2));
        m.wr<uint32_t>(cursor + kCurPos, shl(m.rd<uint32_t>(cursor + kCurKey), m.rd<uint32_t>(cursor + kCurLevel)));
        io.descend(io.user, slot(node, kSlotDescend), node, cursor, source);
        const uint32_t key = m.rd<uint32_t>(cursor + kCurKey);
        m.wr<uint32_t>(cursor + kCurLevel, level);
        m.wr<uint32_t>(cursor + kCurMask, mask);
        if (key == kEnd) return;
        if ((m.rd<uint32_t>(cursor + kCurLast) ^ key) & mask) return;
        m.wr<uint32_t>(cursor + kCurLast, key);
        m.wr<uint32_t>(cursor + kCurPos, shl(key, level));
        restore();
    }
}

}   // namespace hl::physics
