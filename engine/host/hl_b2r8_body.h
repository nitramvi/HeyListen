// Copyright (C) 2026 Sacrappy

/* (HeyListen native engine) RESCUE8: the register-level body of the native unit for the guest function 0x83647b20 (HOT40 rank 9; docs/native-engine/b2-rescue8.md
   has the path map, the layers and the bail sites). Header-only so that the oracle test (tests/test_b2r8_oracle.py: the body replayed against the REAL lifted
   function) and host/hl_b2r8.c use the same text. The including file provides hos.h (GP, G64, G32), hl_replay.h, and `hl_translated`.

   WHAT THE FUNCTION IS (our words). A method of a draw-list "pass" object P: x0 = P, x1 = the range record R (R[0] points to the frame record L, whose u16 at +0 is the
   view index), w2 = a per-element multiplier, x3 = the renderer G (read-only here), w4 = flags F, w5 = the class cls. It gathers, for the objects P's list holds, the
   visible ones into a per-frame record taken from a lock-free ring, with a count a thread-local bump allocator remembers; it writes the number of pieces to R+0x10 and
   returns whether there is any.

   LAYERS (a layer is native only when ALL the paths it can reach are ported; everything else is declined BEFORE the first store):
     layer 0 (here): every object the list holds is skipped (bit 6 of its u16 at +0x86 clear; the u16 count at +0x24 of the list record may be 0) and the sub-object at P+0x90 has the default virtual: only the frame
                     record's slot, the thread bump allocator's alignment and the high-water mark are touched. Nothing else is ported yet.
   Everything not ported is a decline (why != 0); the unit must NOT be switched on outside a replay until the layers cover every path (docs: "bail sites"). */
#ifndef HL_B2R8_BODY_H
#define HL_B2R8_BODY_H
#include <stdint.h>
#include <string.h>

/* the guest's global cells (GOT slots of this build; each holds an address) */
#define B8_CELL_POOL 0x84cb5a10ULL        /* -> a variable holding the base of the per-class pool table (0x18 bytes a class, the bump pointer at +0x10) */
#define B8_CELL_TLSKEY 0x84ca78d0ULL      /* -> a u32: the key of the thread slot that holds the thread's number (1-based) */
#define B8_CELL_SUBOBJ_DEFAULT 0x84cb5d20ULL   /* the default target of the virtual at +0x10 of the sub-object at P+0x90 (the value of the cell itself) */
#define B8_GETTLS 0x851095f0ULL           /* nn::os::GetTlsValue, a translated host function */
#define B8_GETCORE 0x85106270ULL          /* nn::os::GetCurrentCoreNumber */

enum { B8W_OK = 0, B8W_SUBOBJ = 1, B8W_OBJECTS = 2, B8W_NOCALLEE = 3, B8W_FPCR = 4, B8W_KINDS = 8 };

/* mutants (the oracle test only: -DHL_B2R8_MUTANTS): the test must see each one as a mismatch */
#ifdef HL_B2R8_MUTANTS
extern int b8_mutant;
#define B8M(n) (b8_mutant == (n))
#else
#define B8M(n) 0
#endif

typedef struct { int unused; } B8Env;   /* (room for the devirtualised accessors, the ring and the scope-event cells of the next layers) */

static inline uint16_t b8_r16(uint64_t a) { uint16_t v; memcpy(&v, GP(a), 2); return v; }
static inline uint32_t b8_r32(uint64_t a) { uint32_t v; memcpy(&v, GP(a), 4); return v; }
static inline uint64_t b8_r64(uint64_t a) { uint64_t v; memcpy(&v, GP(a), 8); return v; }
static inline void b8_w32(uint64_t a, uint32_t v) { hl_replay_store(a, &v, 4); }
static inline void b8_w64(uint64_t a, uint64_t v) { hl_replay_store(a, &v, 8); }

/* a translated callee on a copy of the caller's context, on a frame below the body's own (the guest's frame is 0x240 bytes under the entry sp) */
static inline uint64_t b8_call1(const Ctx *c, uint64_t guest, uint64_t sp, uint64_t a0, int *ok) {
    A64Fn f = hl_translated(guest);
    if (!f) { *ok = 0; return 0; }
    Ctx cc = *c;
    cc.x[0] = a0;
    cc.x[31] = sp;
    cc.x[29] = sp;
    f(&cc);
    *ok = 1;
    return cc.x[0];
}

/* 1: answered (c holds the results); 0: declined with *why, NOTHING stored, c untouched */
static inline int b2r8_body(Ctx *c, const B8Env *env, int *why) {
    (void)env;
    const uint64_t P = c->x[0], R = c->x[1];
    const int32_t cls = (int32_t)(uint32_t)c->x[5];
    const uint64_t sp = c->x[31] - 0x240;
    /* ---- decisions that need no store ---- */
    const uint64_t L = b8_r64(R);
    const uint32_t view = b8_r16(L);
    const uint64_t list = b8_r64(P + 0x48), subobj = P + 0x90;
    if (b8_r64(b8_r64(subobj) + 0x10) != b8_r64(B8_CELL_SUBOBJ_DEFAULT)) { *why = B8W_SUBOBJ; return 0; }   /* a virtual call with side effects */
    {   /* layer 0: every object of the list is skipped by the guest (bit 6 of its u16 at +0x86 clear: not drawn this frame) */
        const uint32_t nobj = b8_r16(list + 0x24);
        const uint64_t objs = nobj ? b8_r64(list + 0x10) : 0;
        for (uint32_t i = 0; i < nobj; i++)
            if (b8_r16(b8_r64(objs + 8ull * i) + 0x86) >> 6 & 1) { *why = B8W_OBJECTS; return 0; }
    }
    if (!hl_translated(B8_GETTLS) || !hl_translated(B8_GETCORE)) { *why = B8W_NOCALLEE; return 0; }
    /* ---- the frame record's slot of this view: (count, bump pointer) = (0, the class's pool pointer) ---- */
    const uint32_t nslots = b8_r32(list + 0x30);
    const uint64_t slot = b8_r64(list + 0x38) + 16ull * (B8M(1) ? (nslots >= view ? view : 0) : (nslots > view ? view : 0));
    const uint64_t pool_var = b8_r64(B8_CELL_POOL);
    const uint64_t entry = b8_r64(pool_var) + (uint64_t)((int64_t)cls * (B8M(7) ? 0x10 : 0x18));
    const uint64_t first = b8_r64(entry + 0x10);
    b8_w32(slot, 0);
    b8_w64(slot + 8, first);
    if (first) {
        /* the pool's bump pointer advances by (count * 0x28) (the count is 0 here), then is aligned up to 64 */
        const uint64_t again = b8_r64(pool_var) + (uint64_t)((int64_t)cls * 0x18);
        b8_w64(again + 0x10, (b8_r64(again + 0x10) + (B8M(2) ? 0x1f : 0x3f)) & ~(B8M(2) ? 0x1full : 0x3full));
        /* the thread's own record: the high-water mark of its free space */
        int ok = 1;
        const uint64_t base = b8_r64(pool_var);
        const uint64_t n = b8_call1(c, B8_GETTLS, sp, b8_r32(b8_r64(B8_CELL_TLSKEY)), &ok);
        /* the thread's number (1-based) from its slot; without one, the core number (0-based) */
        const uint32_t idx = n ? (uint32_t)n - (B8M(3) ? 0u : 1u) : (uint32_t)b8_call1(c, B8_GETCORE, sp, 0, &ok);
        const uint64_t rec = base + (uint64_t)((int64_t)(int32_t)idx * 0x18);
        const uint32_t used = b8_r32(rec + 8) - b8_r32(rec + 0x10);
        const uint32_t mark = b8_r32(rec + 0x18) + used;
        if (B8M(4) ? mark > b8_r32(rec + 0x1c) : mark < b8_r32(rec + 0x1c)) b8_w32(rec + 0x1c, mark);
    }
    b8_w32(R + 0x10, B8M(6) ? 1 : 0);
    c->x[0] = 0;
    if (!B8M(5)) for (int r = 8; r <= 14; r++) c->vreg[r][1] = 0;   /* the guest's epilogue reloads d8..d14 with 64-bit loads, which clear the upper halves */
    return 1;
}
#endif
