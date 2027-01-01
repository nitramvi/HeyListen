// Copyright (C) 2026 Sacrappy

// Game-free hand cases of hl/math/PlaneSet.h (0x80731c40's plane builder). The exactness of its arithmetic against the game's own lifted
// function is checked by tests/test_planeset_oracle.py (it needs the local lift and says SKIP without it); these cases check the meaning:
// an axis-aligned box gives six inward planes, a repeated call merges instead of appending, a singular matrix declines, the list's cap
// clamps to the first entry as the game does, the reference direction rejects planes that face away from it.
#include <cmath>
#include <cstdio>
#include <cstring>

#include "hl/math/PlaneSet.h"

using namespace hl::math;

static int failures = 0;
static void check(bool c, const char* what) {
    if (!c) {
        std::printf("FAIL %s\n", what);
        failures++;
    }
}

static PlaneSetIn box() {
    PlaneSetIn in{};
    for (int i = 0; i < 16; i++) in.m4[i] = (i % 5 == 0) ? 1.0f : 0.0f;   // identity: the clip box is the volume
    for (int i = 0; i < 12; i++) in.m3[i] = (i % 5 == 0) ? 1.0f : 0.0f;   // (3x4: ones on the diagonal)
    in.z_a = -1.0f;
    in.z_b = 1.0f;
    static const int faces[24] = {0, 1, 5, 4, 3, 2, 6, 7, 0, 3, 7, 4, 1, 2, 6, 5, 0, 1, 2, 3, 4, 5, 6, 7};
    std::memcpy(in.face, faces, sizeof faces);
    return in;
}

int main() {
    // an axis-aligned box [-1,1]^3: six planes, normals along the axes pointing in, offsets 1
    {
        PlaneSetIn in = box();
        PlaneList l{};
        const int r = plane_set(in, l);
        check(r == 1, "box answered");
        check(l.count == 6 && l.count_dirty, "six planes appended");
        int axis_hits = 0;
        for (int i = 0; i < 6; i++) {
            const float* e = l.e[i];
            const float len = std::sqrt(e[0] * e[0] + e[1] * e[1] + e[2] * e[2]);
            check(std::fabs(len - 1.0f) < 1e-6f, "unit normal");
            check(std::fabs(e[3]) > 0.999f && std::fabs(e[3]) < 1.001f, "offset 1 (the box's half size)");
            if ((std::fabs(e[0]) > 0.9999f) + (std::fabs(e[1]) > 0.9999f) + (std::fabs(e[2]) > 0.9999f) == 1) axis_hits++;
            // the centre (the origin) lies on the inner side: n . c <= d
            check(0.0f <= e[3], "centre inside");
        }
        check(axis_hits == 6, "every normal is an axis");
        // the same call again: every direction repeats, nothing is appended, offsets kept (lane writes only)
        PlaneList again = l;
        std::memset(again.dirty, 0, sizeof again.dirty);
        again.count_dirty = false;
        check(plane_set(in, again) == 1, "second call answered");
        check(again.count == 6 && !again.count_dirty, "a repeated direction merges: the count stays");
        bool whole_inside = false;   // (the game stages each plane in the slot the count names, here slot 6, then merges: no listed slot is rewritten whole)
        for (int i = 0; i < 6; i++) whole_inside = whole_inside || (again.dirty[i] & 1);
        check(!whole_inside, "merging writes the offset lane of the listed slots only");
        check((again.dirty[6] & 1) != 0, "the staged entry is written at the slot the count names");
    }
    // a singular matrix: declined, the list untouched
    {
        PlaneSetIn in = box();
        in.m4[15] = 0.0f;
        in.m4[0] = 0.0f;
        PlaneList l{};
        l.count = 3;
        const PlaneList before = l;
        check(plane_set(in, l) == 2, "singular 4x4 declines");
        check(std::memcmp(&l, &before, sizeof l) == 0, "a decline leaves the list as it was");
        PlaneSetIn in2 = box();
        for (int i = 0; i < 12; i++) in2.m3[i] = 0.0f;
        check(plane_set(in2, l) == 2, "singular 3x4 declines");
    }
    // a NaN input declines
    {
        PlaneSetIn in = box();
        in.m4[3] = std::nanf("");
        PlaneList l{};
        check(plane_set(in, l) == 2, "NaN declines");
    }
    // the cap: with the count at 0x18 the staged entry is slot 0 (the game's clamp) and the count grows past the cap
    {
        PlaneSetIn in = box();
        PlaneList l{};
        l.count = kPlaneCap;
        check(plane_set(in, l) == 1, "full list answered");
        check(l.count == (uint32_t)kPlaneCap, "every staged plane repeats slot 0's direction: merged, so the count stays");
        check((l.dirty[0] & 1) != 0, "slot 0 takes the staged entries");
        bool other = false;
        for (int i = 1; i < kPlaneCap; i++) other = other || l.dirty[i];
        check(!other, "no other slot is written");
    }
    // a reference direction: planes whose normal points away from it (dot below -0.001) are not merged
    {
        PlaneSetIn in = box();
        in.has_ref = true;
        in.ref[0] = 1.0f;
        in.ref[1] = 0.0f;
        in.ref[2] = 0.0f;
        PlaneList l{};
        check(plane_set(in, l) == 1, "reference answered");
        check(l.count > 0 && l.count < 6, "some faces are rejected by the reference");
        for (uint32_t i = 0; i < l.count; i++) check(l.e[i][0] > -0.001f, "kept normals do not face away from the reference");
    }
    std::printf(failures ? "plane_set_test: FAILED (%d)\n" : "plane_set_test: ok\n", failures);
    return failures ? 1 : 0;
}
