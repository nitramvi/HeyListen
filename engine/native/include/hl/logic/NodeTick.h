// Copyright (C) 2026 Sacrappy
// Additional terms under GNU GPL v3 section 7(b): see ADDITIONAL-TERMS.md

// HeyListen native engine: the arithmetic the node tick (src/logic/NodeTick.cpp, guest function 0x800e98c0) does itself, with Arm's
// rules: a 32-bit float product with the flags it raises, and the integer operations of its byte-code interpreter (Arm's divide by
// zero and its shifts). Everything else of the tick is pointer chasing and calls back into the translated code.
#ifndef HL_LOGIC_NODETICK_H
#define HL_LOGIC_NODETICK_H
#include <cstdint>

namespace hl::logic {

inline constexpr uint32_t kFpsrIoc = 1u << 0, kFpsrIdc = 1u << 7, kFpsrOfc = 1u << 2, kFpsrUfc = 1u << 3, kFpsrIxc = 1u << 4;

// fmul s, s, s under FPCR = 0 or FZ (fz): the product's bits; the exception flags it raises are ORed into *fpsr (as FPSR's cumulative
// bits: IOC, OFC, UFC, IXC, IDC). A NaN operand gives the first signalling one, else the first quiet one (quieted); 0 * infinity the
// default NaN. FZ flushes a subnormal operand to zero (IDC) and a subnormal result to zero (UFC).
uint32_t fmul32(uint32_t a, uint32_t b, bool fz, uint32_t* fpsr);

// sdiv / msub as Arm does them (no trap): the remainder of a / b, with a / 0 = 0 (so the remainder is a) and INT_MIN / -1 = INT_MIN.
int32_t arm_srem(int32_t a, int32_t b);

}   // namespace hl::logic

#endif
