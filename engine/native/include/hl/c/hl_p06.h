// Copyright (C) 2026 Sacrappy

/* HeyListen native engine: the C surface of the NATIVE batch 2 packet P06 kernels (hl/p06 headers) for the OS layer
   (engine/host/hl_p06.c). Guest addresses are plain integers; the host supplies the way to reach guest memory. */
#ifndef HL_C_P06_H
#define HL_C_P06_H
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

/* ---- 0x80561a20: the copy of a bit-set record ---- */
enum { HL_P06_CLONE_SIZE = 0x404 };
/* 0 answered (img holds the destination bytes of the runs below), 1 the records overlap, 2 an inline length too long */
int hl_p06_clone_build(const void *src, uint64_t src_guest, uint64_t dst_guest, uint64_t vtable, void *img);
unsigned hl_p06_clone_runs(unsigned i, uint32_t *off, uint32_t *len);   /* run i (0 when i is past the last): its offset and length */

/* ---- 0x80364ee0: the reset of a uniform-block collection ---- */
typedef struct {
    void *user;
    uint8_t *(*ptr)(void *user, uint64_t guest);
    void (*store)(void *user, uint64_t guest, const void *p, uint32_t n);
    void (*zero_block)(void *user, uint64_t guest, uint32_t n);
} hl_p06_uniform_env;
typedef struct { uint64_t handle_root, index_table, impl_slot, block_slot; } hl_p06_uniform_addrs;
/* 0 answered, else a decline (1 a negative count, 2 a record whose method is not the common one, 3 a record without an arena) */
int hl_p06_uniform_reset(const hl_p06_uniform_env *env, const hl_p06_uniform_addrs *ad, uint64_t self, int32_t slot_index);

/* ---- 0x803a70c0: the support-distance query of a shape ---- */
typedef struct {
    void *user;
    uint8_t *(*ptr)(void *user, uint64_t guest);
    uint64_t (*call)(void *user, uint64_t fn, const uint64_t *args, unsigned nargs, float s0, float *s0_out);
} hl_p06_extent_env;
typedef struct { uint64_t guard_slot, key_slot; } hl_p06_key;
typedef struct {
    uint64_t kind_fn_slot[3], kind_a_slot0;
    hl_p06_key key_a, key_zero, key_one, key_four, key_compound;
    uint64_t bbox_arg_slot, settings_slot, floor_default, tiny_threshold, prepare_fn, child_fn, self_fn;
} hl_p06_extent_addrs;
/* 0 answered (out, ret set), else a decline (1 a guard byte clear, 2 a value outside the exact rules, 3 a kind not handled, 4 no children,
   5 a child without a placement before any) */
int hl_p06_extent_query(const hl_p06_extent_env *env, const hl_p06_extent_addrs *ad, uint64_t shape, uint64_t ref, uint64_t xf, float d,
                        uint64_t scratch, float *out, float *ret);

#ifdef __cplusplus
}
#endif
#endif
