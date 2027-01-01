// Copyright (C) 2026 Sacrappy

// HeyListen native engine: the C surface (hl/c/hl_b2p16.h) over hl/math/TimerKernels.h.
#include "hl/c/hl_b2p16.h"

#include "hl/math/TimerKernels.h"

extern "C" int hl_b2p16_timers(const HlB2P16In* in, HlB2P16Out* out) { return hl::math::timers_step(*in, *out); }
