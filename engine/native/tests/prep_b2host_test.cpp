// Copyright (C) 2026 Sacrappy

// HeyListen native engine (b2-host): the preparation's decide() into a caller's outputs, and the sharded counter, with no game.
//
// decide_into() / decide() no longer zero and copy the 2.5 KB of the binds' and textures' arrays: a differential against the old
// decide (frozen below as `ref`, its outputs a fully zero-initialized struct as they were) over millions of random inputs built to
// reach every route, every left route, the binds and the texture binds. Every field of the head, and every claimed entry of
// the arrays, must be equal; the arrays are given garbage first so that a read past a count or an entry not written whole shows.
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <thread>
#include <vector>

#include "hl/gfx/Prepare.h"
#include "hl/mem/Tally.h"

using namespace hl;
using gfx::PrepareInputs;
using gfx::PrepareRoute;

#define CHECK(cond) do { if (!(cond)) { std::fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); std::exit(1); } } while (0)

namespace ref {
using gfx::Prepare;
using gfx::kProgramBinder;
using gfx::PrepareOutputs;
using gfx::BufferObject;

struct RefBind {
    uint32_t stage = 0;
    uint64_t slot = 0, address = 0, size = 0;
};
struct RefTexture {
    bool deferred = false;
    uint64_t entry = 0;
    uint64_t texture = 0, sampler = 0;
    uint32_t stages = 0;
    uint32_t stage[3] = {};
    uint64_t slot[3] = {};
};
struct RefOut {
    PrepareRoute route = PrepareRoute::NoMaterial;
    uint32_t result = 0;
    bool state_step = false;
    bool state_recorded = false;
    gfx::PrepareState state;
    bool program_bound = false;
    uint64_t program = 0;
    uint64_t binder = 0, program_object = 0;
    uint32_t program_stages = 0;
    bool mode_written = false;
    uint32_t mode_bits = 0;
    bool id_written[3] = {};
    uint32_t ids[3] = {};
    bool binding_written = false;
    uint32_t block_binding = 0;
    bool word_written[5] = {};
    uint32_t words[5] = {};
    RefBind binds[12];
    RefTexture textures[30];
    uint32_t texture_count = 0;
    uint32_t bind_count = 0;
    uint32_t tail_binds = 0;
    bool drawable_bound = false;
    uint8_t drawable_block = 0;
    bool bind_marked = false;
    bool mask_cleared = false;
    bool mask_written = false;
    uint16_t applied_mask = 0;
    bool marked = false;
    bool call_list = false;
};

namespace {
// (a stage and the byte of a binding word that holds its slot, 0xff none: tag 0xff stages 0, 1, 2 from bytes 0, 2, 1; tag
// 0xfe stages 1, 6, 7 from bytes 2, 0, 1)
constexpr uint32_t kStages[2][3][2] = {{{0, 0}, {1, 2}, {2, 1}}, {{1, 2}, {6, 0}, {7, 1}}};

// One binding word's uniform buffer binds (a changed word): false when the call must go to the translation (an object
// whose methods are not the game's known ones, a storage buffer, a tag other than 0xff and 0xfe, the inline switch).
bool bind_word(const PrepareInputs& in, const BufferObject& b, uint32_t word, RefOut& out) {
    // (the alignment method is asked before anything else, the word -1 included)
    uint32_t align;
    if (b.align_method == in.known.align_fixed) align = 0x100;
    else if (b.align_method == in.known.align_field) align = b.alignment;
    else return false;
    if (word == 0xffffffffu) return true;
    const uint32_t tag = word >> 24;
    if (tag != 0xff && tag != 0xfe) return false;
    // (the ring's slot times the size rounded up to the alignment, in 32 bits, from the base)
    const uint32_t step = (uint32_t)b.slot * (uint32_t)(b.stride >> 4);
    const uint32_t rounded = (b.size + align - 1) & (0u - align);
    const uint64_t address = b.base + (uint64_t)step * rounded;
    // (a stage and the byte of the word that holds its slot, 0xff none: tag 0xff stages 0, 1, 2 from bytes 0, 2, 1; tag 0xfe
    // stages 1, 6, 7 from bytes 2, 0, 1)
    for (const auto& [stage, at] : kStages[tag == 0xff ? 0 : 1]) {
        const uint32_t byte = (word >> (8 * at)) & 0xff;
        if (byte == 0xff) continue;
        if (b.bind_method != in.known.bind_uniform || in.inline_switch) return false;
        RefBind& d = out.binds[out.bind_count++];
        d.stage = stage;
        d.slot = (uint32_t)(int32_t)(int8_t)byte;
        d.address = address;
        d.size = b.size;
        out.bind_marked = true;
    }
    return true;
}

// The texture part's binds (a new id with slots): false when the call must go to the translation (a texture object being
// made ready, a tag other than 0xff and 0xfe, the inline switch for a deferred bind). With mode bit 7 each slot binds the
// handle the block's table holds for it (BindTexturesDeferred, the command buffer marked); without, a handle is asked of
// the device for the slot's texture object and bound (BindTexture).
bool bind_textures(const PrepareInputs& in, uint32_t mode, RefOut& out) {
    const bool deferred = mode & 0x80;
    for (uint32_t i = 0; i < 30; i++) {
        if (!((in.texture_mask >> i) & 1)) continue;
        const PrepareInputs::TextureSlot& s = in.textures[i];
        if (s.word == 0xffffffffu) continue;
        const uint32_t tag = s.word >> 24;
        if (!deferred) {
            if (s.ready) return false;   // (the function waits for the texture or registers it: guest code)
            if (s.texture == 0xffffffffu || s.sampler == -1) continue;
        }
        // (without bit 7 the handle is asked whatever the tag; the binds by the tag, as the uniform blocks')
        if (tag != 0xff && tag != 0xfe) return false;
        RefTexture& d = out.textures[out.texture_count++];
        d.deferred = deferred;
        d.entry = s.entry;
        d.texture = s.texture;
        d.sampler = (uint32_t)(int32_t)s.sampler;
        for (const auto& [stage, at] : kStages[tag == 0xff ? 0 : 1]) {
            const uint32_t byte = (s.word >> (8 * at)) & 0xff;
            if (byte == 0xff) continue;
            if (deferred && in.inline_switch) return false;
            d.stage[d.stages] = stage;
            d.slot[d.stages++] = (uint32_t)(int32_t)(int8_t)byte;
            if (deferred) out.bind_marked = true;
        }
    }
    return true;
}
}   // namespace

RefOut ref_decide(const PrepareInputs& in, bool state_step) {
    RefOut out;
    auto left = [](PrepareRoute r) {
        RefOut none;   // (nothing written, nothing called: the translation does the whole call)
        none.route = r;
        return none;
    };
    if (!in.material) return left(PrepareRoute::NoMaterial);   // (returns 0, nothing written)
    PrepareRoute route = PrepareRoute::Cached;
    if (in.state_key != in.applied_state_key ||
        ((in.mode_bits & 1) && in.material_state != in.applied_material_state)) {
        if (!state_step) return left(PrepareRoute::StateChanged);
        route = PrepareRoute::StateApplied;
        out.state_step = true;
        out.state = in.state;
        const bool record = Prepare::apply_state(out.state, in.state_key, in.state_bits, in.mode_bits, in.flags,
                                        in.blend_target_mask, in.material_state_in);
        out.state_recorded = record && !(in.flags & 0x20000);   // (bit 17: derive and write only)
    }

    // What the rest reads of the block, as the program step leaves it.
    uint32_t mode = in.mode_bits;
    uint16_t applied_mask = in.applied_mask;
    uint8_t applied_drawable_block = in.applied_drawable_block;
    uint32_t block_binding = in.block_binding;
    if (in.program != in.applied_program) {
        if (route == PrepareRoute::Cached) route = PrepareRoute::ProgramBound;
        out.program_bound = true;
        out.program = in.program;
        out.binder = in.context + kProgramBinder;
        out.program_object = in.program_object;
        out.program_stages = in.program_stages;
        const bool defaults1 = in.program_flags & 0x80, defaults2 = in.program_flags & 0x100;
        // (the first part: skipped when the block already uses its defaults and the program does too)
        bool changed = false;
        if (!((mode & 0x1000) && defaults1)) {
            changed = in.interface_id[0] != in.applied_interface_id[0];
            if (changed) out.id_written[0] = true, out.ids[0] = in.interface_id[0];
            mode = defaults1 ? (mode | 0x1000) : (mode & ~0x1000u);
            out.mode_written = true;
            if (changed) {
                if (in.words[0] != in.applied_words[0]) {
                    if (!bind_word(in, in.buffers[0], in.words[0], out)) return left(PrepareRoute::ProgramChanged);
                    out.word_written[0] = true, out.words[0] = in.words[0];
                }
                if (in.words[1] != in.applied_words[1]) return left(PrepareRoute::ProgramChanged);
                if (in.words[2] != in.applied_words[2]) {
                    // (no bind: the per-drawable block's binding word, and its entry marked to be bound again)
                    out.binding_written = true;
                    out.block_binding = block_binding = in.words[2];
                    applied_drawable_block = 0xff;
                }
            }
        }
        // (the second part: likewise with bit 13 and the program's bit 8)
        if (!((mode & 0x2000) && defaults2)) {
            mode = defaults2 ? (mode | 0x2000) : (mode & ~0x2000u);
            out.mode_written = true;
            if (in.interface_id[1] != in.applied_interface_id[1]) {
                out.id_written[1] = true, out.ids[1] = in.interface_id[1];
                for (int w = 3; w < 5; w++)
                    if (in.words[w] != in.applied_words[w]) {
                        if (!bind_word(in, in.buffers[w - 2], in.words[w], out)) return left(PrepareRoute::ProgramChanged);
                        out.word_written[w] = true, out.words[w] = in.words[w];
                    }
                changed = true;
            }
        }
        if (changed) out.mask_cleared = true, applied_mask = 0;
        // (the textures: unless bit 15, a new id with any slot binds them)
        if (!(mode & 0x8000) && in.interface_id[2] != in.applied_interface_id[2]) {
            out.id_written[2] = true, out.ids[2] = in.interface_id[2];
            if ((in.texture_mask & 0x3fffffffu) && !bind_textures(in, mode, out)) return left(PrepareRoute::ProgramChanged);
        }
        out.mode_bits = mode;
        if ((out.bind_count || out.texture_count) && route == PrepareRoute::ProgramBound) route = PrepareRoute::ProgramBuffers;
    }
    if (in.pending) {
        // (the pending bits less the drawable's; any the block has not applied go to the translation, else they are the
        // block's applied bits from now on)
        const uint32_t bits = (uint32_t)in.pending & ~(uint32_t)in.drawable_mask;
        if (bits & ~(uint32_t)applied_mask) return left(PrepareRoute::Masked);
        out.mask_written = true;
        out.applied_mask = (uint16_t)bits;
    }
    out.tail_binds = out.bind_count;
    if (in.view_blocks && in.drawable_block != applied_drawable_block && block_binding != 0xffffffffu) {
        // (the drawable's entry of the per-drawable blocks, bound by the block's binding word; its first use makes it ready
        // through guest code)
        if (!in.drawable_ready || !bind_word(in, in.drawable_buffer, block_binding, out)) return left(PrepareRoute::DrawableBlock);
        out.drawable_bound = true, out.drawable_block = in.drawable_block;
        if (route == PrepareRoute::Cached || route == PrepareRoute::ProgramBound) route = PrepareRoute::ProgramBuffers;
    }
    if (!(mode & 8) || !(in.list_flags & 1)) return left(PrepareRoute::Streams);
    if (in.list_flags & 2) {
        if (in.inline_switch) return left(PrepareRoute::Inline);
        out.marked = out.call_list = true;
    }
    if (in.cluster && ((in.drawable_kinds & 4) || in.cluster_count)) return left(PrepareRoute::Clusters);
    out.route = route;
    out.result = 1;   // (the material entry's first word is not 0)
    return out;
}


}   // namespace ref

namespace {
struct Rng {
    uint64_t s;
    uint64_t next() { s ^= s << 13; s ^= s >> 7; s ^= s << 17; return s; }
    uint32_t below(uint32_t n) { return (uint32_t)(next() % n); }
    bool chance(uint32_t pct) { return below(100) < pct; }
};

uint32_t word(Rng& r) {   // (a binding word: -1, a tag with random bytes, other tags)
    switch (r.below(5)) {
    case 0: return 0xffffffffu;
    case 1: return 0xff000000u | (r.below(4) == 0 ? 0x00ffffffu : (uint32_t)(r.next() & 0xffffffu));
    case 2: return 0xfe000000u | (uint32_t)(r.next() & 0xffffffu);
    case 3: return 0xff000000u | ((uint32_t)(r.next() & 0xff)) | 0x00ffff00u;
    default: return (uint32_t)r.next();
    }
}

gfx::BufferObject buffer(Rng& r, const gfx::KnownMethods& k) {
    gfx::BufferObject b;
    const uint64_t am[] = {k.align_fixed, k.align_field, 0x77};
    const uint64_t bm[] = {k.bind_uniform, k.bind_storage, 0x88};
    b.align_method = am[r.below(r.chance(85) ? 2 : 3)];
    b.bind_method = bm[r.below(r.chance(85) ? 1 : 3)];
    b.size = r.below(0x3000);
    b.slot = (uint16_t)r.below(6);
    b.stride = (uint8_t)(r.below(4) << 4);
    b.base = 0x10000 + r.below(0x1000) * 16;
    b.alignment = 1u << r.below(10);
    return b;
}

PrepareInputs random_inputs(Rng& r) {
    PrepareInputs in;
    in.material = r.chance(93);
    in.known = {0x1000, 0x2000, 0x3000, 0x4000};
    in.state_key = (uint8_t)r.below(4);
    in.applied_state_key = r.chance(75) ? in.state_key : (uint8_t)r.below(4);
    in.state.applied_key = r.chance(50) ? in.applied_state_key : (uint8_t)r.below(4);
    in.mode_bits = 0;
    const uint32_t mb[] = {1, 8, 0x80, 0x200, 0x1000, 0x2000, 0x8000};
    for (uint32_t b : mb)
        if (r.chance(b == 8 ? 80 : 30)) in.mode_bits |= b;
    in.flags = r.chance(20) ? 0x20000 : 0;
    in.state_bits = (uint8_t)r.next();
    in.blend_target_mask = (uint8_t)r.next();
    in.material_state = r.below(3);
    in.applied_material_state = r.chance(70) ? in.material_state : r.below(3);
    in.state.applied_material = r.chance(50) ? in.material_state : r.below(3);
    in.state.offset_enables = (uint8_t)r.below(8);
    in.state.cull_face = (uint8_t)r.below(4);
    in.state.polygon_mode[0] = (uint8_t)r.below(3);
    in.state.polygon_mode[1] = r.chance(70) ? in.state.polygon_mode[0] : (uint8_t)r.below(3);
    in.state.depth_test = (uint8_t)r.below(2), in.state.depth_write = (uint8_t)r.below(2), in.state.depth_func = (uint8_t)r.below(8);
    in.state.blend_targets = (uint32_t)r.next() & 0xff;
    for (auto& c : in.state.blend_color) c = r.chance(50) ? 0 : (uint32_t)r.next();
    for (auto& t : in.state.blend) for (auto& x : t) x = (uint8_t)r.below(6);
    in.state.channel_masks = (uint32_t)r.next();
    in.state.stencil_test = (uint8_t)r.below(2);
    in.state.stencil_ref = (uint32_t)r.next();
    in.material_state_in.id = in.material_state;
    in.material_state_in.kind = (uint8_t)r.below(8);
    in.material_state_in.blend = r.below(2);
    for (auto& c : in.material_state_in.color) c = r.chance(50) ? 0 : (uint32_t)r.next();
    for (auto& t : in.material_state_in.targets) for (auto& x : t) x = (uint8_t)r.below(6);
    in.material_state_in.depth_test = (uint8_t)r.below(2), in.material_state_in.depth_write = (uint8_t)r.below(2);
    in.material_state_in.depth_func = (uint8_t)r.below(8);
    in.program = r.below(3);
    in.applied_program = r.chance(60) ? in.program : r.below(3);
    in.context = 0x5000;
    in.program_object = 0x6000 + r.below(4);
    in.program_stages = r.below(64);
    in.program_flags = (uint16_t)((r.chance(40) ? 0x80 : 0) | (r.chance(40) ? 0x100 : 0));
    for (int i = 0; i < 3; i++) {
        in.interface_id[i] = r.below(3);
        in.applied_interface_id[i] = r.chance(50) ? in.interface_id[i] : r.below(3);
    }
    for (int i = 0; i < 5; i++) {
        in.words[i] = word(r);
        in.applied_words[i] = r.chance(60) ? in.words[i] : word(r);
    }
    for (auto& b : in.buffers) b = buffer(r, in.known);
    in.texture_mask = r.chance(25) ? 0 : (uint32_t)r.next() & (r.chance(50) ? 0x7u : 0x3fffffffu) & ((uint32_t)r.next() | (uint32_t)r.next());
    if (r.chance(10)) in.texture_mask |= 0xc0000000u;
    for (auto& s : in.textures) {
        s.word = word(r);
        s.entry = 0x9000 + r.below(16) * 8;
        s.ready = r.chance(8) ? 1 : 0;
        s.texture = r.chance(10) ? 0xffffffffu : r.below(50);
        s.sampler = r.chance(10) ? (int16_t)-1 : (int16_t)((int)r.below(9) - 2);
    }
    in.device = 0xd000;
    in.inline_switch = r.chance(10);
    in.pending = r.chance(50) ? (uint16_t)0 : (uint16_t)r.below(16);
    in.drawable_mask = (uint16_t)r.below(16);
    in.applied_mask = (uint16_t)r.below(16);
    in.view_blocks = r.chance(40);
    in.drawable_block = (uint8_t)r.below(3);
    in.applied_drawable_block = r.chance(50) ? in.drawable_block : (uint8_t)r.below(3);
    in.block_binding = word(r);
    in.drawable_buffer = buffer(r, in.known);
    in.drawable_ready = r.chance(85);
    in.list_flags = (uint8_t)r.below(4);
    in.cluster = (uint8_t)r.below(2);
    in.drawable_kinds = (uint8_t)r.below(8);
    in.cluster_count = (uint16_t)r.below(2);
    return in;
}

[[noreturn]] void same_failed(int line, const char* what) {
    std::fprintf(stderr, "%s:%d: differs from the old decide: %s\n", __FILE__, line, what);
    std::exit(1);
}
#define SAME(a, b) ((a) == (b) ? (void)0 : same_failed(__LINE__, #a))

void same(const ref::RefOut& r, const gfx::PrepareOutputs& n) {
    SAME((int)r.route, (int)n.route), SAME(r.result, n.result), SAME(r.state_step, n.state_step), SAME(r.state_recorded, n.state_recorded);
    SAME(r.state.applied_key, n.state.applied_key), SAME(r.state.applied_material, n.state.applied_material);
    SAME(r.state.offset_enables, n.state.offset_enables), SAME(r.state.cull_face, n.state.cull_face);
    SAME(r.state.polygon_mode[0], n.state.polygon_mode[0]), SAME(r.state.polygon_mode[1], n.state.polygon_mode[1]);
    SAME(r.state.depth_test, n.state.depth_test), SAME(r.state.depth_write, n.state.depth_write), SAME(r.state.depth_func, n.state.depth_func);
    SAME(r.state.blend_targets, n.state.blend_targets), SAME(r.state.channel_masks, n.state.channel_masks);
    CHECK(std::memcmp(r.state.blend_color, n.state.blend_color, sizeof r.state.blend_color) == 0);
    CHECK(std::memcmp(r.state.blend, n.state.blend, sizeof r.state.blend) == 0);
    SAME(r.state.stencil_test, n.state.stencil_test), SAME(r.state.stencil_func, n.state.stencil_func);
    SAME(r.state.stencil_ref, n.state.stencil_ref), SAME(r.state.stencil_value_mask, n.state.stencil_value_mask);
    SAME(r.state.depth_clamp, n.state.depth_clamp);
    SAME(r.program_bound, n.program_bound), SAME(r.program, n.program), SAME(r.binder, n.binder), SAME(r.program_object, n.program_object);
    SAME(r.program_stages, n.program_stages), SAME(r.mode_written, n.mode_written), SAME(r.mode_bits, n.mode_bits);
    for (int i = 0; i < 3; i++) SAME(r.id_written[i], n.id_written[i]), SAME(r.ids[i], n.ids[i]);
    SAME(r.binding_written, n.binding_written), SAME(r.block_binding, n.block_binding);
    for (int i = 0; i < 5; i++) SAME(r.word_written[i], n.word_written[i]), SAME(r.words[i], n.words[i]);
    SAME(r.texture_count, n.texture_count), SAME(r.bind_count, n.bind_count), SAME(r.tail_binds, n.tail_binds);
    SAME(r.drawable_bound, n.drawable_bound), SAME(r.drawable_block, n.drawable_block), SAME(r.bind_marked, n.bind_marked);
    SAME(r.mask_cleared, n.mask_cleared), SAME(r.mask_written, n.mask_written), SAME(r.applied_mask, n.applied_mask);
    SAME(r.marked, n.marked), SAME(r.call_list, n.call_list);
    for (uint32_t i = 0; i < r.bind_count; i++) {
        SAME(r.binds[i].stage, n.binds[i].stage), SAME(r.binds[i].slot, n.binds[i].slot);
        SAME(r.binds[i].address, n.binds[i].address), SAME(r.binds[i].size, n.binds[i].size);
    }
    for (uint32_t i = 0; i < r.texture_count; i++) {
        const ref::RefTexture& a = r.textures[i];
        const gfx::PrepareOutputs::Texture& b = n.textures[i];
        SAME(a.deferred, b.deferred), SAME(a.entry, b.entry), SAME(a.texture, b.texture), SAME(a.sampler, b.sampler), SAME(a.stages, b.stages);
        for (int k = 0; k < 3; k++) SAME(a.stage[k], b.stage[k]), SAME(a.slot[k], b.slot[k]);
    }
}

void decide_into_is_the_old_decide() {
    Rng r{0x9e3779b97f4a7c15ull};
    uint64_t routes[gfx::kPrepareRoutes] = {}, with_binds = 0, with_textures = 0, deferred = 0, tails = 0;
    gfx::PrepareOutputs reused;   // (kept across calls, with whatever the last left in its arrays)
    std::memset(static_cast<void*>(reused.binds), 0xa5, sizeof reused.binds);
    std::memset(static_cast<void*>(reused.textures), 0x5a, sizeof reused.textures);
    for (int i = 0; i < 3000000; i++) {
        const PrepareInputs in = random_inputs(r);
        const bool state_step = r.chance(90);
        const ref::RefOut want = ref::ref_decide(in, state_step);
        gfx::Prepare::decide_into(in, state_step, reused);
        same(want, reused);
        if (i % 7 == 0) {   // (the by-value form, and an output of garbage arrays)
            gfx::PrepareOutputs v;
            std::memset(static_cast<void*>(v.binds), 0xee, sizeof v.binds);
            std::memset(static_cast<void*>(v.textures), 0xdd, sizeof v.textures);
            gfx::Prepare::decide_into(in, state_step, v);
            same(want, v);
            same(want, gfx::Prepare::decide(in, state_step));
        }
        routes[(int)want.route]++;
        with_binds += want.bind_count > 0, with_textures += want.texture_count > 0, tails += want.tail_binds < want.bind_count;
        for (uint32_t k = 0; k < want.texture_count; k++) deferred += want.textures[k].deferred;
    }
    for (uint32_t k = 0; k < gfx::kPrepareRoutes; k++) std::printf("  route %-16s %llu\n", gfx::route_name((PrepareRoute)k), (unsigned long long)routes[k]);
    std::printf("  with binds %llu, with textures %llu (deferred %llu), with tail binds %llu\n", (unsigned long long)with_binds,
                (unsigned long long)with_textures, (unsigned long long)deferred, (unsigned long long)tails);
    // (the test must reach what it claims to compare)
    for (uint32_t k = 0; k < gfx::kPrepareRoutes; k++) CHECK(routes[k] > 0);
    CHECK(with_binds > 1000 && with_textures > 1000 && deferred > 100 && tails > 100);
}

void the_tally_adds_up_across_threads() {
    static mem::Tally one, many[3];
    CHECK(one.load() == 0 && many[2].load() == 0);
    constexpr int kThreads = 40, kAdds = 20000;   // (more threads than slots: they share)
    std::vector<std::thread> ts;
    for (int t = 0; t < kThreads; t++)
        ts.emplace_back([t] {
            for (int i = 0; i < kAdds; i++) {
                one.fetch_add(1, std::memory_order_relaxed);
                many[t % 3].fetch_add(2);
            }
        });
    for (auto& t : ts) t.join();
    CHECK(one.load() == (uint64_t)kThreads * kAdds);
    uint64_t sum = 0;
    for (auto& m : many) sum += m.load(std::memory_order_relaxed);
    CHECK(sum == 2ull * kThreads * kAdds);
    one.fetch_add(5);
    CHECK(one.load() == (uint64_t)kThreads * kAdds + 5);
}
}   // namespace

int main() {
    decide_into_is_the_old_decide();
    the_tally_adds_up_across_threads();
    std::printf("prep b2-host: ok\n");
    return 0;
}
