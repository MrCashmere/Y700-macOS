// SPDX-License-Identifier: LicenseRef-MITNC-1.1
// Units throughout: MiB, except for the explicitly named physicalBytes.
#pragma once
#include <stdint.h>
namespace fc120gpu {
constexpr uint32_t WindowServerMiB = 1536;
struct Budget { uint32_t wiredMiB, serverMiB; };
constexpr Budget choose(uint64_t physicalBytes, uint32_t recommendedMiB,
                        uint32_t requestedMiB, uint32_t reserveMiB) {
    const uint64_t physicalMiB = physicalBytes >> 20;
    // S120's fallback on unknown memory is fine for its own reference board;
    // FC does not infer a SKU or capacity from an absent measurement.
    const uint32_t wired = requestedMiB ? requestedMiB : recommendedMiB;
    // The unchanged G120 client Info path advertises wired - 2*reserve.
    // Don't publish zero, a wrapped budget, or a cap above board recommendation.
    if (!physicalMiB || !recommendedMiB || recommendedMiB > physicalMiB ||
        reserveMiB != WindowServerMiB || wired <= 2 * WindowServerMiB ||
        wired > recommendedMiB)
        return {};
    return {wired, WindowServerMiB};
}
}
