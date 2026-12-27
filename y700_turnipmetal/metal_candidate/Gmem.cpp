// SPDX-License-Identifier: MIT
// Exercise Mesa's real A8XX descriptor builders. No command is submitted.
#include "tu_clear_blit.h"
#include "tu_cmd_buffer.h"
#include "tu_descriptor_set.h"
#include "tu_image.h"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <array>

static uint32_t loaded[FDL6_TEX_CONST_DWORDS];
static uint64_t layerOffset, flagOffset;
static VkFilter filtering;

template <chip CHIP>
static void r3d_src_common(tu_cmd_buffer *, tu_cs *, const uint32_t *desc, uint64_t layer, uint64_t flags, VkFilter filter) {
    memcpy(loaded, desc, sizeof loaded);
    layerOffset = layer;
    flagOffset = flags;
    filtering = filter;
}

#include "Gmem.inc"

static uint32_t swap() {
    return (loaded[3] & A8XX_TEX_MEMOBJ_3_SWAP__MASK) >> A8XX_TEX_MEMOBJ_3_SWAP__SHIFT;
}

static uint32_t field(unsigned size) {
    struct Command { struct { unsigned index_size; } state; } command{{size}};
    const auto *cmd = &command;
    return
#include "Index.inc"
    0;
}

int main() {
    for (unsigned i : {0u, 1u, 2u, 0xffu}) {
        const auto raw = (i << CP_DRAW_INDX_OFFSET_0_INDEX_SIZE__SHIFT) & CP_DRAW_INDX_OFFSET_0_INDEX_SIZE__MASK;
        assert(field(i) == raw);
    }
    fdl6_view v{};
    v.layer_size = 4096;
    v.ubwc_layer_size = 512;
    for (bool tiled : {false, true}) {
        v.ubwc_enabled = tiled;
        for (bool bgra : {false, true}) {
            v.format = bgra ? PIPE_FORMAT_B8G8R8A8_UNORM : PIPE_FORMAT_R8G8B8A8_UNORM;
            tu_desc_set_swap<A8XX>(v.descriptor, bgra ? WXYZ : WZYX);
            tu_desc_set_swiz<A8XX>(v.descriptor, tu_swiz(Z, X, W, Y));
            r3d_src_gmem_load<A8XX>(nullptr, nullptr, &v, 2);
            assert(layerOffset == 8192 && flagOffset == 1024 && filtering == VK_FILTER_NEAREST);
            // Untouched pixels must survive the read and the target's store swap.
            for (unsigned height : {510u, 512u}) for (unsigned y : {0u, height - 1}) for (unsigned i = 0; i < 12; ++i) {
                const std::array<unsigned, 4> before = {i, (i + y) % 251, 237 - i, 255};
                auto pixel = before;
                if (swap() == WXYZ) std::swap(pixel[0], pixel[2]);
                if (bgra) std::swap(pixel[0], pixel[2]);
                assert(pixel == before);
            }
            auto expected = v;
            tu_desc_set_swiz<A8XX>(expected.descriptor, tu_swiz(X, Y, Z, W));
            assert(!memcmp(expected.descriptor, loaded, sizeof loaded));
            r3d_src_sysmem_load<A8XX>(nullptr, nullptr, &v, 3, VK_FILTER_LINEAR);
            assert(layerOffset == 12288 && flagOffset == 1536 && filtering == VK_FILTER_LINEAR);
            assert(!memcmp(expected.descriptor, loaded, sizeof loaded));
        }
        for (auto f : {PIPE_FORMAT_X24S8_UINT, PIPE_FORMAT_Z24X8_UNORM, PIPE_FORMAT_Z24_UNORM_S8_UINT}) {
            v.format = f;
            tu_desc_set_swap<A8XX>(v.descriptor, WXYZ);
            r3d_src_gmem_load<A8XX>(nullptr, nullptr, &v, 0);
            assert(swap() == WZYX);
        }
    }
    puts("PASS GMEM BGRA/RGBA partial redraw, UBWC offsets, swizzle, system memory and D24");
}
