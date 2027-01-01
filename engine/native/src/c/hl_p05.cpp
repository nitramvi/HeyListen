// Copyright (C) 2026 Sacrappy

// HeyListen native engine: the C surface (hl/c/hl_p05.h) over the kernels of NATIVE batch 2, packet P05.
#include "hl/c/hl_p05.h"

#include "hl/physics/KeyWalk.h"

extern "C" void hl_p05_key_walk(const hl_p05_walk_io* io, uint64_t table_cell, uint64_t walker, uint64_t cursor, uint64_t source) {
    hl::physics::KeyWalkIO k;
    k.mem = io->mem;
    k.user = io->user;
    k.store = io->store;
    k.refresh = io->refresh;
    k.accepts = io->accepts;
    k.descend = io->descend;
    k.next_key = io->next_key;
    hl::physics::key_walk(k, table_cell, walker, cursor, source);
}
