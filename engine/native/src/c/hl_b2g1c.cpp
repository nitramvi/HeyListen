// Copyright (C) 2026 Sacrappy

// HeyListen native engine: the C surface (hl/c/hl_b2g1c.h) over the crowd probe kernel of NATIVE batch 2, group g1c.
#include "hl/c/hl_b2g1c.h"

#include <cstring>

#include "hl/math/CrowdProbe.h"

using namespace hl;

extern "C" int hl_b2g1c_probe(int seg, const hl_b2g1c_in* a, hl_b2g1c_out* out) {
    math::ProbeIn in;
    in.a = a->a; in.p = a->p; in.c = a->c; in.w = a->w; in.e = a->e; in.s = a->s; in.bytes = a->bytes; in.rows = a->rows;
    in.out = a->out; in.k = a->k; in.one = a->one; in.kk = a->kk; in.fz = a->fz != 0;
    math::ProbeOut o;
    const int why = seg ? math::probe_seg(in, o) : math::probe_main(in, o);
    if (why) return why;
    out->result = o.result;
    out->rows_written = o.rows_written;
    out->out_written = o.out_written;
    out->fpsr = o.fpsr;
    if (o.rows_written) std::memcpy(out->rows, o.rows, sizeof out->rows);
    if (o.out_written) std::memcpy(out->out, o.out, sizeof out->out);
    return 0;
}
