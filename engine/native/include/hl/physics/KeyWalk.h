// Copyright (C) 2026 Sacrappy
// Additional terms under GNU GPL v3 section 7(b): see ADDITIONAL-TERMS.md

// HeyListen native engine: the key-ordered tree descent driver of the collision pipeline (guest 0x81855ca0; NATIVE batch 2,
// packet P05, docs/native-engine/b2-p05.md). Our own description of what it does:
//
// A *cursor* (guest x1) walks a tree of nodes in key order for a *walker* (x0) fed by a *source* of ascending keys (x2). The
// cursor keeps the position as a key, a left-aligned position (`pos`), a level (how many key bits the descent has consumed) and
// the matching prefix mask. Each round:
//   1. the walker's own refresh routine (0x81855f40, kept translated) looks the node up for the cursor's position;
//   2. if the remaining span (pos with its unused low bits set, plus one, scaled by the walker's shift) is zero, or the node is a
//      leaf that the node class's acceptance callback (or its default flag) rejects, the next key is pulled from the source;
//   3. otherwise the node is entered: its frame (the cursor's state block, the cursor's vector, the stack depth, level and
//      flags) was saved at the start; a stack entry is pushed (state half-word, position >> shift, node, walker), the level
//      advances by the shift, the node class's descend callback runs, the level and mask come back, and the descent goes on
//      only while the key the callback left is not the end marker and shares the prefix; then the saved frame is put back
//      (flags |= 2) and the round restarts.
// The walk ends on the end marker (0xffffffff) or on a key outside the prefix. Every callback, the refresh included, stays
// the translated code's (a virtual call); this kernel owns only the bookkeeping between them, so the order of the callbacks
// and the final bytes in memory are those of the translation.
#ifndef HL_PHYSICS_KEYWALK_H
#define HL_PHYSICS_KEYWALK_H

#include <cstdint>

namespace hl::physics {

struct KeyWalkIO {
    uint8_t* mem;   // host pointer of guest address 0 (guest memory is linear)
    void* user;
    // every guest store of the kernel (logged while the native is replayed)
    void (*store)(void* user, uint64_t addr, const void* p, uint32_t n);
    // the walker's refresh routine for (walker, cursor)
    void (*refresh)(void* user, uint64_t walker, uint64_t cursor);
    // the node class's acceptance callback at guest address fn, for a node (its second argument is the cursor's state block); its bit 0
    int (*accepts)(void* user, uint64_t fn, uint64_t node, uint64_t state);
    // the node class's descend callback at fn (node, cursor, source)
    void (*descend)(void* user, uint64_t fn, uint64_t node, uint64_t cursor, uint64_t source);
    // the source's next-key function at fn (source); the 32-bit key
    uint32_t (*next_key)(void* user, uint64_t fn, uint64_t source);
};

// Guest address of the cell that holds the node classes' table pointer: read at each use (it is the game's, not ours).
// The table is indexed by the node's class byte (stride 0x200); the descend slot is at +0xf8, the acceptance slot at +0x128.
void key_walk(const KeyWalkIO& io, uint64_t table_cell, uint64_t walker, uint64_t cursor, uint64_t source);

}   // namespace hl::physics

#endif
