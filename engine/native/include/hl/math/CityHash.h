// Copyright (C) 2026 Sacrappy
// Additional terms under GNU GPL v3 section 7(b): see ADDITIONAL-TERMS.md

// HeyListen native engine: the guest's string hash (0x857774e0, a CityHash-family 64-bit hash of a byte string, its own
// variant: the multiplier and the rotations are the guest's). This kernel answers the lengths 0 to 64, the four length
// classes of the guest's code (0; 1..3; 4..8; 9..16; 17..32; 33..64). The 65-and-more loop is not transcribed: the host
// declines it and the translation runs.
#ifndef HL_MATH_CITYHASH_H
#define HL_MATH_CITYHASH_H

#include <cstddef>
#include <cstdint>

namespace hl::math {

// p: the bytes [p, p + len) (read only when len is not zero). Returns false (nothing written) for len above 64.
bool cityhash64_short(const uint8_t* p, size_t len, uint64_t* out);

}   // namespace hl::math

#endif
