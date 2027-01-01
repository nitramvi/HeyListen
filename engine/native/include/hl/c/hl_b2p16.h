// Copyright (C) 2026 Sacrappy

/* HeyListen native engine: the C types and entry point of the NATIVE batch 2 packet P16 kernel (hl/math/TimerKernels.h) for the OS
   layer (engine/host/hl_b2p16.c). The kernel reads nothing and writes nothing: the host reads the record, passes the values, and
   stores what the kernel returns. */
#ifndef HL_C_B2P16_H
#define HL_C_B2P16_H
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

#define HL_B2P16_TIMERS 12   /* the float timers at +0x10 + 4 * i, i = 0..11 */

/* the inputs: the timers as the guest reads them, the step, the two flag bits (flag1 and flag2: bit 0 of each), the byte at +0x48 */
typedef struct HlB2P16In {
    float t[HL_B2P16_TIMERS];
    float step;
    uint32_t flag1, flag2;
    uint8_t b48;
} HlB2P16In;

/* the outputs: the stored timers (bit i of store: timer i is stored at +0x10 + 4 * i with value t[i]), the byte at +0x49 (always
   stored), the byte at +0x48 (stored with value b48 only when store48), and the result */
typedef struct HlB2P16Out {
    float t[HL_B2P16_TIMERS];
    uint32_t store;
    uint8_t b48, b49;
    uint32_t store48;
    uint32_t ret;
} HlB2P16Out;

/* 0 answered, 2 declined (a NaN, infinity or subnormal input, or a result outside the exact rules: nothing to store) */
int hl_b2p16_timers(const HlB2P16In *in, HlB2P16Out *out);

#ifdef __cplusplus
}
#endif
#endif
