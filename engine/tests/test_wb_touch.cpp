// Copyright (C) 2026 Sacrappy

// gpu/vk/wb_touch.h: the write-back put off until the CPU touches the page (RX_VK_WB_TOUCH). Built and run by test_wb_touch.py.
#include "../gpu/vk/wb_touch.h"
#include <cstdio>

static int fails = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL line %d: %s\n", __LINE__, #c); fails++; } } while (0)

int main() {
    using namespace wb_touch;
    CHECK(on(nullptr) && on("") && !on("0") && on("1"));   // (default on)
    // the own-stamp rule: on with the touch unless said
    CHECK(own_stamp(nullptr, true) && !own_stamp(nullptr, false) && own_stamp("1", false) && !own_stamp("0", true));
    // a dirty page is a CPU write unless its generation is the GPU's own stamp
    CHECK(!cpu_wrote(false, 7, 0, true));
    CHECK(cpu_wrote(true, 7, 0, true));          // (never looked at by a write-back)
    CHECK(!cpu_wrote(true, 7, 7, true));         // (the GPU's own binding stamp)
    CHECK(cpu_wrote(true, 8, 7, true));          // (written since)
    CHECK(cpu_wrote(true, 7, 7, false));         // (the rule off: as before)
    // no shadow needed with the touch rule
    CHECK(page_known(true, false) && !page_known(false, false) && page_known(false, true));
    // settled only when the writer was done
    CHECK(settled(10, 10) && settled(9, 10) && !settled(11, 10));
    // kept after arming only when no CPU write is unaccounted for
    CHECK(keep_after_arm(5, 5, 0));
    CHECK(!keep_after_arm(6, 5, 0));             // (a capture stamped a CPU write meanwhile)
    CHECK(!keep_after_arm(5, 5, 1));             // (a write mark since the last scan)
    CHECK(!keep_after_arm(5, 5, -1));            // (cannot be told: not put off)
    // promotion: more than the limit within the window
    {
        Faults f;
        bool p = false;
        for (int i = 0; i < 64; i++) p |= note_fault(f, 100, 60, 64);
        CHECK(!p);
        CHECK(note_fault(f, 101, 60, 64));       // (the 65th in the window)
        Faults g;
        for (int i = 0; i < 64; i++) note_fault(g, 100, 60, 64);
        CHECK(!note_fault(g, 160, 60, 64));      // (a new window)
        CHECK(g.count == 1 && g.from == 160);
        Faults z;
        for (int i = 0; i < 1000; i++) CHECK(!note_fault(z, 1, 60, 0));   // (0: never promoted)
    }
    CHECK(promote_limit(nullptr) == 32 && promote_limit("0") == 0 && promote_limit("-3") == 0 && promote_limit("10") == 10);
    CHECK(window_frames(nullptr) == 60 && window_frames("0") == 1 && window_frames("120") == 120);
    CHECK(wait_ms(nullptr) == 250 && wait_ms("0") == 1 && wait_ms("40") == 40);
    if (fails) return 1;
    std::printf("PASS: wb_touch rules\n");
    return 0;
}
