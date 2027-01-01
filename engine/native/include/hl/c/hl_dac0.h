// Copyright (C) 2026 Sacrappy
// Additional terms under GNU GPL v3 section 7(b): see ADDITIONAL-TERMS.md

// HeyListen native engine: the C surface of the cloth integrate operator's general routine (hl/physics/IntegrateGen.h) for the OS
// layer (engine/host/hl_dac0.c). Pointers are host pointers to the guest's memory; addresses are guest addresses.
#ifndef HL_C_DAC0_H
#define HL_C_DAC0_H
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    uint8_t *mem;        // the guest's memory: guest address a is mem + a
    uint64_t obj, mat, p4, p5;
    float dt;
    int fz;              // FPCR.FZ
    uint64_t scratch;    // guest address of 0x40 bytes of dead stack (the bit-4 frame builder: not used while that path declines)
    void *user;
    int (*sinf_)(void *user, float x, float *out);
    int (*atan2_)(void *user, float s0, float s1, float s2, float *out);
    int (*frames_)(void *user, uint64_t obj, uint64_t buf, uint32_t type, uint64_t mat);
    void (*store)(void *user, uint64_t addr, const void *p, uint32_t n);
} hl_dac0_args;

#define HL_DAC0_WHY_COUNT 9
// 0: answered (the stores were made through a->store); otherwise a reason (index into hl_dac0_why_name) and nothing was stored
int hl_dac0_run(const hl_dac0_args *a);
const char *hl_dac0_why_name(int why);

#ifdef __cplusplus
}
#endif
#endif
