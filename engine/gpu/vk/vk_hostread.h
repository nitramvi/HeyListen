// Copyright (C) 2026 Sacrappy
// (b2-host) The memory type of a buffer the CPU reads every frame what the GPU wrote into it (the readback rings: the early culling
// results, the exposure meter's and the 0x40 / 0x2000 slots' ring, the exposure sums).
//
// They took the first host-visible, coherent type outside the device-local heap, in the driver's index order. A GPU that has both a
// write-combined and a cached type of that kind lists the write-combined one first, and the CPU's every read of it is an uncached read
// over the bus: the memcpy of the 0x3980 culling results under rx_nvn_invalidate was 0.11 ms a frame in the Market and the Field (rank 7,
// 0x80365f00), and the stamp it polls is read the same way at every turn of its wait. A type that is also HOST_CACHED holds the same bytes
// under the same barriers (host coherence is what the stamp protocols rest on, cached or not) and is read at memory speed: tried first,
// the old choice after it. RX_VK_HOST_READ_CACHED=0: the old choice only.
#pragma once

#include <cstdlib>

#include "vk_internal.h"

namespace mkwvk {

inline uint32_t host_read_memory_type(uint32_t memory_type_bits, const char* what) {
    static const bool cached_first = !(getenv("RX_VK_HOST_READ_CACHED") && atoi(getenv("RX_VK_HOST_READ_CACHED")) == 0);
    const VkMemoryPropertyFlags want = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
    uint32_t type = UINT32_MAX;
    for (int pass = cached_first ? -1 : 0; pass < 2 && type == UINT32_MAX; pass++)   // (system memory first: the host reads it every frame)
        for (uint32_t i = 0; i < dev.memory.memoryTypeCount && type == UINT32_MAX; i++) {
            const VkMemoryPropertyFlags f = dev.memory.memoryTypes[i].propertyFlags;
            if (!(memory_type_bits >> i & 1) || (f & want) != want) continue;
            if (pass < 0 ? (!(f & VK_MEMORY_PROPERTY_HOST_CACHED_BIT) || (f & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT)) :
                           (!pass && (f & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT)))
                continue;
            type = i;
        }
    if (type != UINT32_MAX)
        logf("vk: %s: ring in memory type %u (%s)", what, type,
             (dev.memory.memoryTypes[type].propertyFlags & VK_MEMORY_PROPERTY_HOST_CACHED_BIT) ? "host cached" : "not host cached: the host's reads are uncached");
    return type;
}

}   // namespace mkwvk
