// Copyright (C) 2026 Sacrappy

/* HeyListen native engine: the C surface of the NATIVE batch 2 group g7 kernels for the OS layer (engine/host/hl_b2g7.c). `mem` is the
   host address of guest address 0. */
#ifndef HL_C_B2G7_H
#define HL_C_B2G7_H
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

enum { HL_B2G7_MAX_EDITS = 256 };

typedef struct { uint64_t addr; uint8_t value; } hl_b2g7_flag;
typedef struct { uint64_t addr; uint32_t words; float v[7]; } hl_b2g7_row;
typedef struct {
    uint64_t ret;
    uint32_t nflags, nrows;
    hl_b2g7_flag flag[HL_B2G7_MAX_EDITS];
    hl_b2g7_row row[HL_B2G7_MAX_EDITS];
    uint32_t combined;   /* bones combined (a counter) */
} hl_b2g7_out;

/* 0x8031ef80 (hl/math/PoseSync.h): 0 answered (store the edits, x0 = ret), 1 an array overlaps another range, 2 a value outside the
   exact rules, 3 data not in the shape the kernel follows. A call that does not answer has written nothing. */
int hl_b2g7_model_space(const void *mem, uint64_t pose, uint32_t index, hl_b2g7_out *out);

#ifdef __cplusplus
}
#endif
#endif
