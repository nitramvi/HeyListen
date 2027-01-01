// Copyright (C) 2026 Sacrappy
// Additional terms under GNU GPL v3 section 7(b): see ADDITIONAL-TERMS.md

// HeyListen native engine: the guest's string hash for lengths 0 to 64 (hl/math/CityHash.h). Integer arithmetic only: every
// multiply, rotate and shift in the guest's order, 64-bit wrapping, little-endian loads.
#include "hl/math/CityHash.h"

#include <cstring>

namespace hl::math {

namespace {

constexpr uint64_t K0 = 0xc3a5c85c97cb3127ull;
constexpr uint64_t K1 = 0xb492b66fbe98f273ull;
constexpr uint64_t K2 = 0x9ae16a3b2f90404full;
constexpr uint64_t K3 = 0xc949d7c7509e6557ull;
constexpr uint64_t KM = 0x9ddfea08eb382d69ull;

inline uint64_t ld64(const uint8_t* p) {
    uint64_t v;
    std::memcpy(&v, p, 8);
    return v;
}
inline uint32_t ld32(const uint8_t* p) {
    uint32_t v;
    std::memcpy(&v, p, 4);
    return v;
}
inline uint64_t rotr(uint64_t v, unsigned k) { return k ? (v >> k) | (v << (64 - k)) : v; }
inline uint64_t shiftmix(uint64_t v) { return v ^ (v >> 47); }

}   // namespace

bool cityhash64_short(const uint8_t* p, size_t len, uint64_t* out) {
    const uint64_t n = (uint64_t)len;
    if (len == 0) {
        *out = K2;
        return true;
    }
    if (len <= 3) {
        const uint64_t a = p[0], b = p[len >> 1], c = p[len - 1];
        const uint64_t y = a | (b << 8);
        const uint64_t z = n | (c << 2);
        *out = shiftmix((z * K3) ^ (y * K2)) * K2;
        return true;
    }
    if (len <= 8) {
        const uint32_t a = ld32(p), b = ld32(p + len - 4);
        const uint64_t x = (n + (uint64_t)(uint32_t)(a << 3)) ^ (uint64_t)b;
        const uint64_t r = x * KM;
        const uint64_t s = ((uint64_t)b ^ (r >> 47)) ^ r;
        *out = shiftmix(s * KM) * KM;
        return true;
    }
    if (len <= 16) {
        const uint64_t a = ld64(p), b = ld64(p + len - 8);
        const uint64_t t = rotr(b + n, (unsigned)(n & 63));
        const uint64_t q = (t ^ a) * KM;
        const uint64_t s = t ^ (q >> 47);
        const uint64_t u = (s ^ q) * KM;
        *out = (shiftmix(u) * KM) ^ b;
        return true;
    }
    if (len <= 32) {
        const uint64_t a0 = ld64(p), a1 = ld64(p + 8);
        const uint64_t b0 = ld64(p + len - 16), b1 = ld64(p + len - 8);
        const uint64_t m = a0 * K1;
        const uint64_t w = rotr(m - a1, 43);
        const uint64_t s1 = m + n;
        const uint64_t v = b1 * K2;
        const uint64_t h = rotr(v, 30) + w;
        const uint64_t g0 = b0 * K0 + h;
        const uint64_t r20 = rotr(a1 ^ K3, 20);
        const uint64_t q = s1 + r20 - v;
        const uint64_t P = (g0 ^ q) * KM;
        const uint64_t R = (q ^ (P >> 47)) ^ P;
        *out = shiftmix(R * KM) * KM;
        return true;
    }
    if (len <= 64) {
        const uint64_t a0 = ld64(p), a1 = ld64(p + 8), c0 = ld64(p + 16), c1 = ld64(p + 24);
        const uint64_t b0 = ld64(p + len - 16), b1 = ld64(p + len - 8);
        const uint64_t d0 = ld64(p + len - 32), d1 = ld64(p + len - 24);
        const uint64_t V = (b0 + n) * K0 + a0;
        const uint64_t W = V + a1;
        const uint64_t W2 = W + c0;
        const uint64_t Hh = rotr(W, 7) + rotr(V, 37) + rotr(V + c1, 52) + rotr(W2, 31);
        const uint64_t z = d0 + c0;
        const uint64_t U = d1 + z;
        const uint64_t Y = (b1 + c1) + z;
        const uint64_t U2 = U + b0;
        const uint64_t Z1 = U2 + (b1 + c1) + Hh;
        const uint64_t Z2 = (c1 + rotr(z, 37)) + rotr(U, 7) + rotr(Y, 52);
        const uint64_t P = Z1 * K0;
        const uint64_t Q = (W2 + Z2) + rotr(U2, 31);
        uint64_t R = Q * K2 + P;
        R ^= R >> 47;
        R = R * K0 + Hh;
        R ^= R >> 47;
        *out = R * K2;
        return true;
    }
    return false;
}

}   // namespace hl::math
