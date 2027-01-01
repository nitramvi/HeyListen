// Copyright (C) 2026 Sacrappy

// HeyListen native engine: the run iterator of NATIVE batch 2, packet P31 (0x800a8120; hl/math/BoxRuns.cpp). It walks the boxes of
// one list (32-byte min/max boxes, from the list base plus the sum of the counts of the earlier lists) and hands out the first run of
// boxes that pass a box test and the planes of a query block, keeping its position in a 16-byte cursor the caller owns.
#ifndef HL_MATH_BOX_RUNS_H
#define HL_MATH_BOX_RUNS_H

#include <cstdint>

#include "hl/math/BoneRows.h"

namespace hl::math {

struct RunResult {
    int32_t w0 = 0;          // 1 when a run was found
    bool store = false;      // the cursor is written: idx at +0, res at +8, cnt at +0xc (false: the list index was out of range)
    uint32_t idx = 0, res = 0, cnt = 0;
};

// ctx: the context (its list pointer at +0 (P), P's record base at +0x18, P's count byte at +0x5b, the boxes at +0x40); cur: the cursor;
// qb: the query block (boxes Q0 at +0, Q1 at +0x10, the box-test flag at +0xe4, the plane count at +0xe0, plane normals at +0x20 + 32 k,
// plane distances at +0x30 + 32 k); w3: the list index. 1 answered, 0 declined (nothing written: the guest's stores are these).
int box_run(const BoneMem& mem, uint64_t ctx, uint64_t cur, uint64_t qb, int32_t w3, RunResult& r);

}  // namespace hl::math

#endif
