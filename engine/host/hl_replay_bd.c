// Copyright (C) 2026 Sacrappy

/* (HeyListen native engine, REPLAY2) The standard boundary callees of the write-log replay (hl_replay.h HlBoundary): the SDK's mutex and event
   calls and the allocator. A CHECK build only. A unit lists the ones it uses (HL_REPLAY_BOUNDS / HL_REPLAY_UNIT_B).

   Where each is caught:
   - the SDK calls are host functions (nn_os_sync.c HLE, reached by the lifted code through a64_hooks.c's f_<address>): the HLE bodies start with
     HL_REPLAY_BOUNDARY(&hlb_...), which records the call in the translated run and answers it from the record in the native run.
   - the allocator 0x80ab8e00 is a lifted function that already has an HL_GATE (hl_math.c): the HL_GATE macro asks hl_replay_nested_gate first while
     a replay runs, so nothing changes in the lift or in that gate; the boundary's switch (gate_on) is turned on when a unit that lists it is wanted.
   - a virtual call (blr) is caught by the lifted indirect call's hook (nx2/rtgen.py A64_ICALL, a64_slog_icall) when its target is a listed
     boundary's: a boundary with vslot/voff names the target as *(*vslot + voff). */
#include "hl_replay.h"

#if defined(A64_STORE_LOG)
extern volatile int hl_gate_on_80ab8e00;   /* (hl_math.c's HL_GATE of the allocator) */

#define HLB(var, addr, nm, kind, nargs, rx, rv, slot, off, on) const HlBoundary var = {(addr), (nm), (kind), (nargs), (rx), (rv), (slot), (off), (on)}
HLB(hlb_mutex_lock, 0x851047f0ULL, "mutex lock (0x83c62460)", HLB_CALL, 1, 0, 0, 0, 0, NULL);
HLB(hlb_mutex_unlock, 0x851048a0ULL, "mutex unlock (0x83c62470)", HLB_CALL, 1, 0, 0, 0, 0, NULL);
HLB(hlb_event_wait, 0x85101740ULL, "event wait (0x83c62cb0)", HLB_WAIT, 1, 0, 0, 0, 0, NULL);
HLB(hlb_event_set, 0x85101620ULL, "event set (0x83c62cd0)", HLB_CALL, 1, 0, 0, 0, 0, NULL);
HLB(hlb_event_clear, 0x85101710ULL, "event clear (0x83c62ce0)", HLB_CALL, 1, 0, 0, 0, 0, NULL);
HLB(hlb_alloc, 0x80ab8e00ULL, "allocator (0x80ab8e00)", HLB_CALL, 2, 3, 0, 0, 0, &hl_gate_on_80ab8e00);
#endif
typedef int hl_replay_bd_unit_t;   /* (a normal build: nothing above) */
