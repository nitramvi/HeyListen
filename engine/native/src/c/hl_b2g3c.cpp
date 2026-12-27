// Copyright (C) 2026 Sacrappy
// Additional terms under GNU GPL v3 section 7(b): see ADDITIONAL-TERMS.md

// The C surface of the NATIVE batch 2 group g3c kernel (hl/c/hl_b2g3c.h).
#include "hl/c/hl_b2g3c.h"

#include <cstring>
#include <vector>

#include "hl/math/ColliderFrame.h"

extern "C" int hl_b2g3c_collider(const hl_b2g3c_env* env, uint64_t set, uint64_t post, hl_b2g3c_store* buf, uint32_t cap, uint32_t* nstores,
                                 uint64_t* colliders, uint64_t* items, int* ran) {
    thread_local std::vector<hl::math::ColliderStore> out;
    hl::math::ColliderEnv e;
    e.at = env->at;
    e.user = env->user;
    e.getter_slot = env->getter_slot;
    e.setter_slot = env->setter_slot;
    e.zero_vec = env->zero_vec;
    hl::math::ColliderStats st;
    const int32_t count = [&] {
        uint32_t c;
        std::memcpy(&c, env->at(env->user, set + 0x10), 4);
        return (int32_t)c;
    }();
    *ran = count >= 1;
    const int why = hl::math::collider_frames(e, set, post, out, st);
    if (why) return why;
    if (out.size() > cap) return hl::math::CF_ALIAS;
    for (size_t i = 0; i < out.size(); i++) {
        buf[i].addr = out[i].addr;
        buf[i].n = out[i].n;
        std::memcpy(buf[i].data, out[i].data, 64);
    }
    *nstores = (uint32_t)out.size();
    *colliders = st.colliders;
    *items = st.items;
    return 0;
}
