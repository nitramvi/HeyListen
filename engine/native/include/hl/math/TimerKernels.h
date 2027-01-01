// Copyright (C) 2026 Sacrappy
// Additional terms under GNU GPL v3 section 7(b): see ADDITIONAL-TERMS.md

// HeyListen native engine: the timer step of NATIVE batch 2, packet P16 (TRIAGE1), written from what it computes (0x82e61f80):
// twelve float timers are counted down by a step. A timer above zero is decremented and clamped at zero, unless a flag freezes it
// (the flag bits pick one of four families of timers; each family has its own rule for the byte at +0x49 and for the result).
// Every float comparison goes through hl/math/Exact.h's Guard: a NaN, infinity or subnormal input declines.
#ifndef HL_MATH_TIMERKERNELS_H
#define HL_MATH_TIMERKERNELS_H

#include "hl/c/hl_b2p16.h"

namespace hl::math {

constexpr int kTimersAnswered = 0;
constexpr int kTimersDeclined = 2;

// Answers the step. Writes out only when it answers; a declined call writes nothing.
int timers_step(const HlB2P16In& in, HlB2P16Out& out);

}   // namespace hl::math

#endif
