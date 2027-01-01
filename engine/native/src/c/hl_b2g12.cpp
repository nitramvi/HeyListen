// Copyright (C) 2026 Sacrappy

// HeyListen native engine: the C surface (hl/c/hl_b2g12.h) over the kernels of NATIVE batch 2, group g12.
#include "hl/c/hl_b2g12.h"

#include <cstring>

#include "hl/math/AnimCurve.h"
#include "hl/math/ArmScalar.h"
#include "hl/math/RotStep.h"

using namespace hl;

extern "C" int hl_b2g12_rot_step(const hl_b2g12_rot_args* a, hl_b2g12_rot_out* o) {
    math::RotStepArgs k;
    k.rec = a->rec;
    k.p = a->p;
    k.tbl = a->tbl;
    k.ident = a->ident;
    k.damped = a->damped != 0;
    k.dt = a->dt;
    k.fz = a->fz != 0;
    k.user = a->user;
    k.powf = a->powf;
    math::RotStepOut r;
    const int why = math::rot_step(k, r);
    if (why) return why;
    std::memcpy(o->v00, r.v00, 16);
    std::memcpy(o->v10, r.v10, 16);
    std::memcpy(o->v20, r.v20, 16);
    std::memcpy(o->v30, r.v30, 16);
    o->w40 = r.w40;
    o->s44 = r.s44;
    return 0;
}

extern "C" int hl_b2g12_curve_wrap(const hl_b2g12_wrap_in* a, hl_b2g12_wrap_out* o) {
    math::WrapIn k;
    k.obj = a->obj;
    k.st = a->st;
    k.acc = a->acc;
    k.t = a->t;
    k.fz = a->fz != 0;
    math::WrapOut r;
    const int why = math::curve_wrap(k, r);
    if (why) return why;
    o->s = r.s;
    o->s_written = r.s_written;
    o->store_acc = r.store_acc;
    o->acc_out = r.acc_out;
    o->action = r.action == math::WrapAction::none ? HL_B2G12_NONE : r.action == math::WrapAction::set_segment ? HL_B2G12_SET_SEGMENT : HL_B2G12_CALL;
    o->seg_idx = r.seg_idx;
    o->seg_lo = r.seg_lo;
    o->seg_hi = r.seg_hi;
    o->tbl_off = r.tbl_off;
    return 0;
}

extern "C" int hl_b2g12_curve_inline(const hl_b2g12_inline_in* a, hl_b2g12_inline_out* o) {
    math::InlineIn k;
    k.obj = a->obj;
    k.st = a->st;
    k.arr = a->arr;
    k.seg_set = a->seg_set != 0;
    k.seg_idx = a->seg_idx;
    k.seg_lo = a->seg_lo;
    k.seg_hi = a->seg_hi;
    k.t = a->t;
    k.acc = a->acc;
    k.fz = a->fz != 0;
    math::InlineOut r;
    const int why = math::curve_inline(k, r);
    if (why) return why;
    o->result = r.result;
    o->d3 = r.d3;
    o->d4 = r.d4;
    o->d1c = r.d1c;
    o->st3 = r.st3;
    o->st4 = r.st4;
    o->b1c = r.b1c;
    return 0;
}

extern "C" uint32_t hl_b2g12_fadd32(uint32_t a, uint32_t b, int fz, uint32_t* flags) {
    return math::arm_fadd32(a, b, fz != 0, flags);
}
