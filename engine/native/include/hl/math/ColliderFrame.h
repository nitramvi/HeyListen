// Copyright (C) 2026 Sacrappy
// Additional terms under GNU GPL v3 section 7(b): see ADDITIONAL-TERMS.md

// HeyListen native engine: the cloth collider frame setup (guest 0x80162aa0; docs/native-engine/b2-g3c.md).
//
// The guest function takes a cloth operator's collider set (a count at +0x10, 0x78-byte collider records at +0x18) and, for every
// collider that is enabled, for every frame item of its shape (groups of 64-byte matrices) that has a bone attached, builds the
// item's frame from the item matrix (three axes, normalised, optionally re-aimed along the line to another item of the shape,
// optionally put through a post transform, scaled per axis, moved by the set's origin) and writes it as the 64-byte matrix of the
// bone in the owner model. It returns 1 (0 when a value is NaN or a vector is too short to normalise).
//
// This file answers the main configuration: the direct accessors of the owner (the class has the default getter and setter, no
// virtual call), a blend of exactly 1.0, the frame forms that need no callee (the guest's callees 0x8002b0a0, 0x803c76b0, 0x8016ae60,
// 0x839f93e0 and the sin / cos helper stay with the translation: a call that needs one is declined). Nothing is written until the
// whole answer is final: the stores come back as a list (a 64-byte matrix per item and the owner's flag halfword), applied by the caller
// in order. A decline leaves memory as it was and the translated function runs.
#ifndef HL_MATH_COLLIDERFRAME_H
#define HL_MATH_COLLIDERFRAME_H

#include <cstdint>
#include <vector>

namespace hl::math {

// Why a call was given up (0 = answered).
enum ColliderWhy : int {
    CF_OK = 0,
    CF_MODE = 1,      // a configuration this version does not take (set flag bit 21, a record flag that selects another path, ...)
    CF_VIRTUAL = 2,   // an owner class with another accessor than the default (the guest would call it)
    CF_BLEND = 3,     // a blend weight other than 1.0 (the guest's second path, with a sin / cos call)
    CF_VALUE = 4,     // a value outside the exact rules (subnormal, infinity, a tiny result, ...)
    CF_FAIL = 5,      // the guest's own failure exit (a NaN, a vector too short to normalise, a zero determinant, a null object)
    CF_CALL = 6,      // a frame mode whose guest path calls a helper (normalise in place, frame composition)
    CF_ALIAS = 7,     // a read that overlaps a pending write, or too many writes
};

// One item's frame, inputs and output: the pure float part. All arrays are in the guest's lane order.
struct FrameIn {
    float row[3][3];        // the item matrix rows 0..2 (x y z): the three axes
    float t[3];             // its row 3: the translation
    bool has_tgt;           // the shape's other item (record flag bit 6 and a non-negative link): the aim
    float tgt[3];           // that item's translation
    bool f4, b1;            // element flags (+0x7c) bit 2, bit 1
    int32_t raw;            // the collider record's mode word (+0x34)
    float e[4];             // element +0x80..+0x8c (used when b1 is clear)
    float sc[3];            // element +0x30, +0x34, +0x38: the per-axis scale
    bool has_post;          // set flag bit 10: the post transform (three rows of four)
    float post[3][4];
    float off[3];           // the set's origin (+0x128, or zero)
    bool has_objoff;        // the owner object's offset (+0x2d0): subtracted from the translation on output
    float objoff[3];
};
// out: four rows of four floats as the guest stores them: A0 xyz 0, A1 xyz 0, A2 xyz 0, T xyz 0. Returns 0 or a ColliderWhy
// (out is then unspecified).
int collider_item_frame(const FrameIn& in, float out[16]);

struct ColliderEnv {
    const uint8_t* (*at)(void* user, uint64_t guest);   // a readable host pointer for the guest address (the object it points into)
    void* user;
    uint64_t getter_slot;     // 0x84ca30b0: where the guest keeps the default +0x78 accessor it compares against
    uint64_t setter_slot;     // 0x84ca30a8: ... the default +0x70 setter
    uint64_t zero_vec;        // 0x83f04f90: the zero vector the guest substitutes for the origin
};

struct ColliderStore {
    uint64_t addr;
    uint32_t n;               // 2 (the owner's flag halfword) or 64 (a matrix)
    uint8_t data[64];
};

struct ColliderStats {
    uint64_t colliders = 0, items = 0, stores = 0;
};

// set: guest address of the collider set (x0); post: the post transform argument (x1, read when the set's flag bit 10 is set).
// On CF_OK, `out` holds the writes in the guest's order and nothing has been written.
int collider_frames(const ColliderEnv& env, uint64_t set, uint64_t post, std::vector<ColliderStore>& out, ColliderStats& st);

}   // namespace hl::math

#endif
