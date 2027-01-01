// gpu/vk/start_trim.h: when the process's memory leaves the working set at the title. tests/test_start_trim.py builds and runs it.
#include "../gpu/vk/start_trim.h"

#include <cstdio>

static int failed = 0;
static void check(bool ok, const char* what) {
    if (!ok) {
        failed++;
        printf("FAIL: %s\n", what);
    }
}

int main() {
    using namespace start_trim;
    check(after_s(nullptr, true) == 10 && after_s("", true) == 10, "unset on an integrated GPU: 10 s");
    check(after_s(nullptr, false) == 0, "unset on a card: never");
    check(after_s("0", true) == 0, "0: never");
    check(after_s("25", true) == 25 && after_s("25", false) == 25, "a number: on, on any GPU");
    check(after_s("x", true) == 10 && after_s("-3", true) == 10 && after_s("5s", false) == 0, "not a whole number: as unset");
    check(after_s("9999", true) == 600, "ten minutes at most");
    check(worth(17000, 32000) && worth(8000, 32000), "a quarter of the RAM or more");
    check(!worth(7999, 32000) && !worth(17000, 0), "less, or the RAM not known: left alone");
    check(scope(nullptr) == 1 && scope("") == 1 && scope("1") == 1 && scope("x") == 1 && scope("22") == 1, "the driver's blocks by default");
    check(scope("2") == 2, "2: the whole process");
    check(block((2ull << 20) - 1) == kSmall && block(2ull << 20) == kPipelines && block((16ull << 20) - 1) == kPipelines, "2 to 16 MB");
    check(block(16ull << 20) == kMiddle && block((1ull << 30) - 1) == kMiddle && block(1ull << 30) == kHuge, "16 MB to 1 GB, and over");
    check(!cold(kSmall) && cold(kPipelines) && !cold(kMiddle) && cold(kHuge), "textures and staging (the middle) stay");
    return failed != 0;
}
