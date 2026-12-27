// Copyright (C) 2026 Sacrappy
// Additional terms under GNU GPL v3 section 7(b): see ADDITIONAL-TERMS.md

// HeyListen native engine: the C surface (hl/c/hl_dac0.h) over the cloth integrate operator's general routine.
#include "hl/c/hl_dac0.h"

#include "hl/physics/IntegrateGen.h"

using namespace hl;

static_assert(HL_DAC0_WHY_COUNT == physics::GEN_COUNT, "hl_dac0.h follows hl/physics/IntegrateGen.h");

extern "C" int hl_dac0_run(const hl_dac0_args* a) {
    physics::GenArgs g{};
    g.mem = a->mem;
    g.obj = a->obj;
    g.mat = a->mat;
    g.p4 = a->p4;
    g.p5 = a->p5;
    g.dt = a->dt;
    g.fz = a->fz != 0;
    g.scratch = a->scratch;
    g.cb.user = a->user;
    g.cb.sinf_ = a->sinf_;
    g.cb.atan2_ = a->atan2_;
    g.cb.frames_ = a->frames_;
    g.cb.store = a->store;
    return physics::integrate_gen(g);
}

extern "C" const char* hl_dac0_why_name(int why) {
    static const char* const names[physics::GEN_COUNT] = {"answered", "fpcr", "value", "virtual", "vtable", "alias", "shape", "tiny-dt", "mode2"};
    return why >= 0 && why < physics::GEN_COUNT ? names[why] : "?";
}
