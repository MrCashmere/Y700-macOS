// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#pragma once
#include <stddef.h>

namespace y700::metal4 {

// Accept an empty range at end without overflowing the sum of its fields.
constexpr bool contains(size_t extent, size_t first, size_t count)
{
    return first <= extent && count <= extent - first;
}

// Descriptor ceilings are independent per table, not just physical array sizes.
struct Bindings {
    size_t buffers=0, textures=0, samplers=0;
    constexpr bool fits(size_t b, size_t t, size_t s) const {
        return buffers<=b && textures<=t && samplers<=s;
    }
    constexpr bool buffer(size_t i) const { return i<buffers; }
    constexpr bool texture(size_t i) const { return i<textures; }
    constexpr bool sampler(size_t i) const { return i<samplers; }
};

struct CopyPlan {
    bool allowed;
    bool reverse;
};

constexpr CopyPlan transfer(size_t sourceCount, size_t targetCount, size_t first,
                            size_t target, size_t count, bool samePool)
{
    if (!contains(sourceCount, first, count) || !contains(targetCount, target, count))
        return {false, false};
    // Only actual overlap needs a backwards traversal. Subtraction is safe.
    return {true, samePool && target > first && target - first < count};
}

// Common to the runtime and offline tests. Validate the full move before
// modifying a view, including zero-length ranges; never apply a partial move.
template<class Copy>
bool copyViews(size_t sourceCount, size_t targetCount, size_t first,
               size_t target, size_t count, bool samePool, Copy copy)
{
    const auto plan = transfer(sourceCount, targetCount, first, target, count, samePool);
    if (!plan.allowed) return false;
    // Same pool + same range is already installed. Avoid copying a descriptor
    // onto itself in backend copyTexture (memcpy requires disjoint ranges).
    if (samePool && first == target) return true;
    for (size_t i = 0; i < count; ++i) {
        const size_t at = plan.reverse ? count - 1 - i : i;
        copy(first + at, target + at);
    }
    return true;
}

}
