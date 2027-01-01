// Copyright (C) 2026 Sacrappy

// HeyListen native engine: the bone-row loop of NATIVE batch 2, packet P31 (hl/math/BoneRows.cpp). For each index i in [first, last)
// it writes one 64-byte output matrix O_i, from the record of i (a flags word, a 16-bit key K into the matrix array and the record
// array, and the rows of a 4x4 block), and the matrix M_K. Four paths by the flags (see the .cpp); the output is written in index order
// and a later index may read an earlier output as its M_K, exactly as the guest's stores would make it.
#ifndef HL_MATH_BONE_ROWS_H
#define HL_MATH_BONE_ROWS_H

#include <cstdint>

namespace hl::math {

// a guest read: 1 when the n bytes at addr were copied to p, 0 when that range is not guest memory
struct BoneMem {
    int (*read)(void* ctx, uint64_t addr, void* p, uint64_t n);
    void* ctx;
};

// recs: the 96-byte records (flags word at +0, V at +0x10, the block at +0x20..+0x5f); mats: the 64-byte matrices (O_i is written
// at mats + 64 i); table: the 16-bit keys at table + 88 i + 34. out: the output bytes of [first, last) (64 each), cap: its size.
// 1 answered (out holds the bytes the guest writes, in order), 0 declined (nothing to undo). Empty ranges answer with no bytes.
int bone_rows(const BoneMem& mem, uint64_t recs, uint64_t mats, uint64_t table, int32_t first, int32_t last, uint8_t* out, uint32_t cap);

}  // namespace hl::math

#endif
