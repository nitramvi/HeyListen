// Copyright (C) 2026 Sacrappy

/* Game-free test of the RESCUE8 recorder's table (host/hl_b2r8_rec.h): keys, histogram, the FIXED verdict, overflow, the report text. */
#include "hl_b2r8_rec.h"
#include <stdlib.h>

static int failed;
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); failed = 1; } } while (0)

int main(void) {
    static B8Rec r;
    char buf[8192];
    CHECK(!b8_fixed(&r));
    CHECK(b8_bucket(0) == 0 && b8_bucket(1) == 1 && b8_bucket(2) == 2 && b8_bucket(3) == 3 && b8_bucket(4) == 3 && b8_bucket(5) == 4 && b8_bucket(8) == 4);
    CHECK(b8_bucket(9) == 5 && b8_bucket(16) == 5 && b8_bucket(17) == 6 && b8_bucket(64) == 7 && b8_bucket(128) == 8 && b8_bucket(129) == 9 && b8_bucket(-5) == 0);
    for (int i = 0; i < 10; i++) {
        B8Key *k = b8_key(&r, 0x1000, 0x2000, 0x3000);
        CHECK(k && r.n == 1);
        r.calls++;
        b8_note(k, 1, i, 5);
    }
    CHECK(b8_fixed(&r));
    CHECK(r.k[0].calls == 10 && r.k[0].ecnt_min == 0 && r.k[0].ecnt_max == 9 && r.k[0].ecnt_sum == 45 && r.k[0].objs_sum == 50);
    CHECK(r.k[0].hist[0] == 1 && r.k[0].hist[1] == 1 && r.k[0].hist[2] == 1 && r.k[0].hist[3] == 2 && r.k[0].hist[4] == 4 && r.k[0].hist[5] == 1);
    int len = b8_format(&r, buf, sizeof buf);
    CHECK(len > 0 && strstr(buf, "FIXED (one pair of targets)") && strstr(buf, "count-target 0x2000") && strstr(buf, "min 0 max 9 mean 4.50"));
    /* another vtable with the SAME two targets keeps FIXED; a different element target breaks it */
    B8Key *kv = b8_key(&r, 0x1100, 0x2000, 0x3000);
    CHECK(kv && r.n == 2 && b8_fixed(&r));
    kv->calls = 1;
    r.n--;   /* (back to one key for the next check) */
    /* a second key breaks FIXED */
    B8Key *k2 = b8_key(&r, 0x1000, 0x2000, 0x3008);
    CHECK(k2 && r.n == 2 && !b8_fixed(&r));
    b8_note(k2, 0, 0, 3);   /* the count accessor could not be run */
    CHECK(k2->ecnt_fail == 1 && k2->calls == 1 && k2->ecnt_max == INT32_MIN);
    len = b8_format(&r, buf, sizeof buf);
    CHECK(strstr(buf, "NOT fixed") && strstr(buf, "count accessor never run"));
    /* the same key is found again, not duplicated */
    CHECK(b8_key(&r, 0x1000, 0x2000, 0x3008) == k2 && r.n == 2);
    /* overflow */
    for (int i = 0; i < 40; i++) b8_key(&r, 0x9000 + (uint64_t)i, 1, 2);
    CHECK(r.n == B8_KEYS && r.overflow > 0 && !b8_fixed(&r));
    len = b8_format(&r, buf, sizeof buf);
    CHECK(strstr(buf, "TABLE OVERFLOW"));
    /* a tiny buffer never overruns */
    char small[40];
    len = b8_format(&r, small, sizeof small);
    CHECK(len < (int)sizeof small && small[len] == 0 || len == (int)sizeof small - 1);
    printf(failed ? "FAILED\n" : "b2r8 rec: ok\n");
    return failed;
}
