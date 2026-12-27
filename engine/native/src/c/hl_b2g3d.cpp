// Copyright (C) 2026 Sacrappy
// Additional terms under GNU GPL v3 section 7(b): see ADDITIONAL-TERMS.md

// The C surface of the NATIVE batch 2 group g3 unit "bvhq" (hl/c/hl_b2g3d.h).
#include "hl/c/hl_b2g3d.h"

#include "hl/math/BvhQuery.h"

namespace {
const hl_b2g3d_env* E(void* u) { return static_cast<const hl_b2g3d_env*>(u); }
uint8_t* fwd_at(void* u, uint64_t a) { return E(u)->at(E(u)->user, a); }
void fwd_store(void* u, uint64_t a, const void* p, uint32_t n) { E(u)->store(E(u)->user, a, p, n); }
int fwd_node(void* u, uint64_t id, uint64_t rec) { return E(u)->node_filter(E(u)->user, id, rec); }
int fwd_leaf(void* u, uint64_t id) { return E(u)->leaf_filter(E(u)->user, id); }
}   // namespace

extern "C" void hl_b2g3d_query(const hl_b2g3d_env* env, const hl_b2g3d_args* a, hl_b2g3d_stats* s) {
    hl::math::BvhEnv e;
    e.at = fwd_at;
    e.store = fwd_store;
    e.node_filter = fwd_node;
    e.leaf_filter = fwd_leaf;
    e.user = const_cast<hl_b2g3d_env*>(env);
    hl::math::BvhArgs k;
    k.sys = a->sys;
    k.handle = a->handle;
    k.box = a->box;
    k.out = a->out;
    k.stack = a->stack;
    k.table = a->table;
    k.consts = a->consts;
    k.has_filter = a->has_filter != 0;
    k.fz = a->fz != 0;
    hl::math::BvhStats st;
    hl::math::bvh_query(e, k, st);
    s->flags = st.flags;
    s->popped = st.popped;
    s->visited = st.visited;
    s->leaves = st.leaves;
    s->appended = st.appended;
    s->links = st.links;
    s->rejected = st.rejected;
}
