// Copyright (C) 2026 Sacrappy

/* (0x8027ce80 too, the p10 scan: only its FRAME is probed, see oracle_scan_probe) The lifted 0x8168d7c0 (the p14 "range") and 0x80561a20 (the p06 "clone") as oracles (tests/test_p14fix_oracle.py copies their text into f_*.h in a temporary
   folder at run time: nothing of the game is kept in the repo). A guest window is mapped at the runtime's host base. The host functions they call are made up
   here: the strlen import (0x85747d40), the memcpy import (0x8572f020, behind the stub 0x83c62370), and the range's fatal path (0x8505a1d0, 0x8168db30: only flagged). */
#include <math.h>
#include <immintrin.h>
#define A64_POLL(c) ((void)0)
#include "a64.h"
#include <stdio.h>
#include <string.h>
#include <windows.h>
int oracle_fatal;
void f_85747d40(Ctx *__restrict A64_NOESC c);
void f_8505a1d0(Ctx *__restrict A64_NOESC c);
void f_8168db30(Ctx *__restrict A64_NOESC c);
void f_8572f020(Ctx *__restrict A64_NOESC c);
void f_81271130(Ctx *__restrict A64_NOESC c);
void f_812b9c10(Ctx *__restrict A64_NOESC c);
#include "f_8168d7c0.h"
#include "f_80561a20.h"
#include "f_8027ce80.h"
void f_85747d40(Ctx *__restrict A64_NOESC c) { c->x[0] = (uint64_t)strlen((const char *)A64_PTR(c->x[0])); }
void f_8505a1d0(Ctx *__restrict A64_NOESC c) { (void)c; oracle_fatal |= 1; }
void f_8168db30(Ctx *__restrict A64_NOESC c) { (void)c; oracle_fatal |= 2; }
void f_8572f020(Ctx *__restrict A64_NOESC c) { memmove(A64_PTR(c->x[0]), A64_PTR(c->x[1]), (uint32_t)c->x[2]); }
void hos_fpcr_follow(void) {}
A64Fn a64_lookup(uint64_t addr) { (void)addr; return 0; }
void a64_icall_site(Ctx *A64_NOESC c, uint64_t target, uint64_t *site) { (void)c; (void)target; (void)site; abort(); }
uint8_t *oracle_mem(void) { return A64_PTR(0); }
int oracle_init(void) {
    void *m = VirtualAlloc((void *)(A64_HOST_BASE + 0x10000), 0x100000, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    return m != 0;
}
/* 0x8168d7c0(x0 output, w1 capacity, x2 list record, x3 parameter block) -> w0 */
uint32_t oracle_range(uint64_t out, uint32_t cap, uint64_t list, uint64_t prm) {
    Ctx c;
    memset(&c, 0, sizeof c);
    c.x[31] = 0x108000;
    c.x[0] = out; c.x[1] = cap; c.x[2] = list; c.x[3] = prm;
    f_8168d7c0(&c);
    return (uint32_t)c.x[0];
}
/* 0x80561a20(x0 destination record, x1 source record) */
void oracle_clone(uint64_t dst, uint64_t src) {
    Ctx c;
    memset(&c, 0, sizeof c);
    c.x[31] = 0x108000;
    c.x[0] = dst; c.x[1] = src;
    f_80561a20(&c);
}

/* the p10 scan's callees: the getter returns the word at +0x40; the emit appends a 16-byte slot to the list and records the registers the guest calls it with */
uint64_t oracle_emit_x1, oracle_emit_sp, oracle_emit_x29, oracle_emit_n;
void f_81271130(Ctx *__restrict A64_NOESC c) { memcpy(&c->x[0], A64_PTR(c->x[0] + 0x40), 8); }
void f_812b9c10(Ctx *__restrict A64_NOESC c) {
    oracle_emit_x1 = c->x[1]; oracle_emit_sp = c->x[31]; oracle_emit_x29 = c->x[29]; oracle_emit_n++;
    uint64_t end;
    memcpy(&end, A64_PTR(c->x[0] + 8), 8);
    end += 16;
    memcpy(A64_PTR(c->x[0] + 8), &end, 8);
}
/* 0x8027ce80(x0 context, w1 item, x2, x3 masks, x4 parameter block, w5 slot) with the entry sp 0x108000 */
void oracle_scan(uint64_t ctx, uint32_t item, uint64_t m2, uint64_t m3, uint64_t blk, uint32_t slot) {
    Ctx c;
    memset(&c, 0, sizeof c);
    c.x[31] = 0x108000;
    c.x[29] = 0x1234;
    c.x[0] = ctx; c.x[1] = item; c.x[2] = m2; c.x[3] = m3; c.x[4] = blk; c.x[5] = slot;
    f_8027ce80(&c);
}
