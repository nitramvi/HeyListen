// Copyright (C) 2026 Sacrappy

/* (HeyListen native engine) RESCUE8, the recorder of the owner-accessor targets of the guest function 0x83647b20 (rank 9: 0.55 ms a frame in Field).
   The pure part, with no host dependency (so that a game-free test can build it): a small table keyed on (vtable, target of slot +0x1e8, target of slot
   +0x1f0) with per-key call counts and the element counts the +0x1e8 accessor answered, plus a few small tallies. host/hl_b2r8.c fills it from the gate. */
#ifndef HL_B2R8_REC_H
#define HL_B2R8_REC_H
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define B8_KEYS 24
#define B8_HIST 10   /* element counts: 0, 1, 2, 3-4, 5-8, 9-16, 17-32, 33-64, 65-128, more */

typedef struct {
    uint64_t vt, t_cnt, t_elem;      /* the owner's vtable and the targets of its slots +0x1e8 (count) and +0x1f0 (element) */
    int64_t calls, ecnt_sum, objs_sum;
    int32_t ecnt_min, ecnt_max;
    int64_t hist[B8_HIST];           /* histogram of the element count */
    int64_t ecnt_fail;               /* calls whose count accessor could not be run (no translation) */
    uint32_t w_cnt[8], w_elem[8];    /* the first guest instruction words of each target, read once (0 when unreadable) */
    int words;
} B8Key;

typedef struct {
    B8Key k[B8_KEYS];
    int n;
    int64_t overflow;                /* calls whose key did not fit */
    int64_t calls;
    /* per call tallies */
    int64_t flag4_set, flag5_set;    /* w4 bit 4 (the profiler / frame-record path) and bit 5 */
    int64_t slot90_default, slot90_other;   /* the virtual at +0x10 of the vtable of the object at owner+0x90: the guest's default cell or not */
    int64_t objs_total, objs_zero_calls;
    /* per object tallies (the first B8_OBJ_SCAN objects of a call) */
    int64_t o_scanned, o_bit6, o_bit5, o_bit0, o_bit3, o_bit9;
    int64_t o_v28_def1, o_v28_def2, o_v28_other, o_v28_none;
} B8Rec;

static inline int b8_bucket(int64_t n) {
    if (n <= 2) return n < 0 ? 0 : (int)n;
    if (n <= 4) return 3;
    if (n <= 8) return 4;
    if (n <= 16) return 5;
    if (n <= 32) return 6;
    if (n <= 64) return 7;
    if (n <= 128) return 8;
    return 9;
}

/* the entry of a key, inserted when new; NULL (and the overflow counted) when the table is full */
static inline B8Key *b8_key(B8Rec *r, uint64_t vt, uint64_t t_cnt, uint64_t t_elem) {
    for (int i = 0; i < r->n; i++)
        if (r->k[i].vt == vt && r->k[i].t_cnt == t_cnt && r->k[i].t_elem == t_elem) return &r->k[i];
    if (r->n >= B8_KEYS) { r->overflow++; return NULL; }
    B8Key *k = &r->k[r->n++];
    memset(k, 0, sizeof *k);
    k->vt = vt; k->t_cnt = t_cnt; k->t_elem = t_elem;
    k->ecnt_min = INT32_MAX; k->ecnt_max = INT32_MIN;
    return k;
}

static inline void b8_note(B8Key *k, int have_count, int32_t ecnt, uint32_t nobj) {
    k->calls++;
    k->objs_sum += nobj;
    if (!have_count) { k->ecnt_fail++; return; }
    k->ecnt_sum += ecnt;
    if (ecnt < k->ecnt_min) k->ecnt_min = ecnt;
    if (ecnt > k->ecnt_max) k->ecnt_max = ecnt;
    k->hist[b8_bucket(ecnt)]++;
}

/* the verdict: 1 when every call so far saw ONE pair of targets (count, element) whatever the owner's vtable (several classes may share the two accessors),
   0 otherwise (or nothing seen, or a full table) */
static inline int b8_fixed(const B8Rec *r) {
    if (!r->n || r->overflow) return 0;
    for (int i = 1; i < r->n; i++)
        if (r->k[i].t_cnt != r->k[0].t_cnt || r->k[i].t_elem != r->k[0].t_elem) return 0;
    return r->k[0].calls > 0;
}

/* the text of the report (n bytes at most), ends with a newline; returns its length */
static inline int b8_format(const B8Rec *r, char *buf, int n) {
    int o = 0;
#define B8P(...) do { if (o < n) o += snprintf(buf + o, (size_t)(n - o), __VA_ARGS__); } while (0)
    B8P("hl b2r8 rec: %lld calls, %d distinct (vtable, +0x1e8, +0x1f0) keys%s, accessor targets %s\n", (long long)r->calls, r->n,
        r->overflow ? " (TABLE OVERFLOW)" : "", b8_fixed(r) ? "FIXED (one pair of targets)" : r->n ? "NOT fixed" : "not seen");
    for (int i = 0; i < r->n; i++) {
        const B8Key *k = &r->k[i];
        B8P("hl b2r8 rec: key %d vtable %#llx count-target %#llx elem-target %#llx: %lld calls, objects %.1f a call, elements/object", i, (unsigned long long)k->vt,
            (unsigned long long)k->t_cnt, (unsigned long long)k->t_elem, (long long)k->calls, k->calls ? (double)k->objs_sum / (double)k->calls : 0.0);
        if (k->calls > k->ecnt_fail)
            B8P(" min %d max %d mean %.2f hist(0,1,2,3-4,5-8,9-16,17-32,33-64,65-128,more)", (int)k->ecnt_min, (int)k->ecnt_max,
                (double)k->ecnt_sum / (double)(k->calls - k->ecnt_fail));
        else
            B8P(" (count accessor never run)");
        for (int h = 0; h < B8_HIST; h++) B8P(" %lld", (long long)k->hist[h]);
        if (k->ecnt_fail) B8P("; count accessor not run %lld", (long long)k->ecnt_fail);
        B8P("\n");
        if (k->words) {
            B8P("hl b2r8 rec: key %d count-target words", i);
            for (int w = 0; w < 8; w++) B8P(" %08x", k->w_cnt[w]);
            B8P("; elem-target words");
            for (int w = 0; w < 8; w++) B8P(" %08x", k->w_elem[w]);
            B8P("\n");
        }
    }
    B8P("hl b2r8 rec: w4 bit4 set in %lld calls, bit5 in %lld; the virtual at +0x10 of owner+0x90's vtable: default %lld, other %lld; objects %lld in all (%lld calls with none)\n",
        (long long)r->flag4_set, (long long)r->flag5_set, (long long)r->slot90_default, (long long)r->slot90_other, (long long)r->objs_total,
        (long long)r->objs_zero_calls);
    B8P("hl b2r8 rec: objects scanned %lld: flags bit6 %lld bit5 %lld bit0 %lld bit3 %lld bit9 %lld; virtual +0x28 of the object's +0x10: default-1 %lld default-2 %lld other %lld none %lld\n",
        (long long)r->o_scanned, (long long)r->o_bit6, (long long)r->o_bit5, (long long)r->o_bit0, (long long)r->o_bit3, (long long)r->o_bit9,
        (long long)r->o_v28_def1, (long long)r->o_v28_def2, (long long)r->o_v28_other, (long long)r->o_v28_none);
#undef B8P
    return o < n ? o : n - 1;
}
#endif
