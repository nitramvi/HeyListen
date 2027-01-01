// Copyright (C) 2026 Sacrappy

// HeyListen native engine: the C surface (hl/c/hl_p06.h) over the kernels of NATIVE batch 2, packet P06.
#include "hl/c/hl_p06.h"

#include "hl/p06/Clone.h"
#include "hl/p06/Extent.h"
#include "hl/p06/Uniform.h"

using namespace hl;

extern "C" int hl_p06_clone_build(const void* src, uint64_t src_guest, uint64_t dst_guest, uint64_t vtable, void* img) {
    return p06::clone_build(static_cast<const uint8_t*>(src), src_guest, dst_guest, vtable, static_cast<uint8_t*>(img));
}

extern "C" unsigned hl_p06_clone_runs(unsigned i, uint32_t* off, uint32_t* len) {
    if (i >= p06::kCloneRunCount) return 0;
    *off = p06::kCloneRuns[i].off;
    *len = p06::kCloneRuns[i].len;
    return 1;
}

extern "C" int hl_p06_uniform_reset(const hl_p06_uniform_env* env, const hl_p06_uniform_addrs* ad, uint64_t self, int32_t slot_index) {
    const p06::Env e{env->user, env->ptr, env->store, env->zero_block};
    const p06::UniformAddrs a{ad->handle_root, ad->index_table, ad->impl_slot, ad->block_slot};
    return (int)p06::uniform_reset(e, a, self, slot_index);
}

extern "C" int hl_p06_extent_query(const hl_p06_extent_env* env, const hl_p06_extent_addrs* ad, uint64_t shape, uint64_t ref, uint64_t xf,
                                   float d, uint64_t scratch, float* out, float* ret) {
    const p06::ExtentEnv e{env->user, env->ptr, env->call};
    p06::ExtentAddrs a{};
    for (int i = 0; i < 3; i++) a.kind_fn_slot[i] = ad->kind_fn_slot[i];
    a.kind_a_slot0 = ad->kind_a_slot0;
    a.key_a = {ad->key_a.guard_slot, ad->key_a.key_slot};
    a.key_zero = {ad->key_zero.guard_slot, ad->key_zero.key_slot};
    a.key_one = {ad->key_one.guard_slot, ad->key_one.key_slot};
    a.key_four = {ad->key_four.guard_slot, ad->key_four.key_slot};
    a.key_compound = {ad->key_compound.guard_slot, ad->key_compound.key_slot};
    a.bbox_arg_slot = ad->bbox_arg_slot;
    a.settings_slot = ad->settings_slot;
    a.floor_default = ad->floor_default;
    a.tiny_threshold = ad->tiny_threshold;
    a.prepare_fn = ad->prepare_fn;
    a.child_fn = ad->child_fn;
    a.self_fn = ad->self_fn;
    p06::ExtentResult r{};
    const p06::ExtentWhy why = p06::extent_query(e, a, shape, ref, xf, d, scratch, r);
    if (why != p06::ExtentWhy::ok) return (int)why;
    *out = r.out;
    *ret = r.ret;
    return 0;
}
