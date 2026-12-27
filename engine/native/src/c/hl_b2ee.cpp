// Copyright (C) 2026 Sacrappy

// HeyListen native engine: the C surface (hl/c/hl_b2ee.h) over the RESCUE10 kernels.
#include "hl/c/hl_b2ee.h"

#include <cstring>
#include <memory>

#include "hl/app/ObjStateStep.h"
#include "hl/app/RecordStep.h"
#include "hl/math/VertexPush.h"

namespace {
static_assert(hl::math::kVpMaxEntries == HL_B2EE_MAX_ENTRIES, "the C header and the kernel agree on the entry cap");
}

extern "C" int hl_b2ee_push(const HlB2EEMem* mem, uint64_t x0, uint64_t x1, uint64_t x2, uint64_t x3, uint64_t tpidr, uint64_t sp, uint32_t s0bits,
                            HlB2EEPushOut* out) {
    static thread_local std::unique_ptr<hl::math::VpOut> scratch;
    if (!scratch) scratch.reset(new hl::math::VpOut());
    hl::math::VpMem m{mem->read, mem->ctx};
    hl::math::VpArgs a{x0, x1, x2, x3, tpidr, sp, s0bits};
    const int rc = hl::math::vertex_push(m, a, *scratch);
    if (rc != hl::math::VP_ANSWERED) return rc;
    out->nstores = scratch->nstores;
    static_assert(sizeof(HlB2EEStore) == sizeof(hl::math::VpStore), "same layout");
    std::memcpy(out->stores, scratch->stores, sizeof(HlB2EEStore) * scratch->nstores);
    out->fpsr_add = scratch->fpsr_add;
    out->set_x0 = scratch->set_x0;
    out->x0val = scratch->x0val;
    return HL_B2EE_ANSWERED;
}

extern "C" int hl_b2ee_objstep(const HlB2EEMem* mem, uint64_t obj, uint32_t flags, uint32_t w2, uint32_t w3, uint32_t w4, uint64_t sp, HlB2EEObjOut* out) {
    static_assert(hl::app::kOsMaxRuns == HL_B2EE_MAX_RUNS, "the C header and the kernel agree on the run cap");
    static_assert(sizeof(HlB2EERun) == sizeof(hl::app::OsRun), "same layout");
    hl::app::OsMem m{mem->read, mem->ctx};
    hl::app::OsArgs a{obj, flags, w2, w3, w4, sp};
    hl::app::OsOut o{};
    const int rc = hl::app::obj_state_step(m, a, o);
    switch (rc) {
    case hl::app::OS_ANSWERED: break;
    case hl::app::OS_CALL: return HL_B2EE_CALL;
    case hl::app::OS_READ: return HL_B2EE_READ;
    case hl::app::OS_OVERLAP: return HL_B2EE_OVERLAP;
    default: return HL_B2EE_BIG;
    }
    out->nruns = o.nruns;
    std::memcpy(out->runs, o.runs, sizeof(HlB2EERun) * o.nruns);
    out->set_x0 = o.set_x0;
    out->x0val = o.x0val;
    out->stage = o.stage;
    return HL_B2EE_ANSWERED;
}

extern "C" int hl_b2ee_record(const HlB2EEMem* mem, uint64_t x1, uint64_t x2, uint64_t sp, int fz, HlB2EERecOut* out) {
    static_assert(hl::app::kRsMaxRuns == HL_B2EE_MAX_RECRUNS, "the C header and the kernel agree on the run cap");
    static_assert(sizeof(HlB2EERun) == sizeof(hl::app::RsRun), "same layout");
    hl::app::RsMem m{mem->read, mem->ctx};
    hl::app::RsArgs a{x1, x2, sp, fz != 0};
    hl::app::RsOut o{};
    const int rc = hl::app::record_step(m, a, o);
    switch (rc) {
    case hl::app::RS_ANSWERED: break;
    case hl::app::RS_PATH: return HL_B2EE_CALL;
    case hl::app::RS_READ: return HL_B2EE_READ;
    case hl::app::RS_OVERLAP: return HL_B2EE_OVERLAP;
    case hl::app::RS_VALUE: return HL_B2EE_VALUE;
    default: return HL_B2EE_BIG;
    }
    out->nruns = o.nruns;
    std::memcpy(out->runs, o.runs, sizeof(HlB2EERun) * o.nruns);
    out->total = o.total;
    out->stage = o.stage;
    return HL_B2EE_ANSWERED;
}
