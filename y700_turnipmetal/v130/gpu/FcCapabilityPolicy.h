// SPDX-License-Identifier: LicenseRef-MITNC-1.1
#pragma once
#include <stdint.h>
#include <stddef.h>
#include <string.h>

namespace fc130gpu {
// Retain the G130 WindowServer render-pass blur and XR10 policy. Do not
// identify a different process as the compositor merely by a name prefix.
inline bool compositor(const char *name) {
    return name && strcmp(name, "WindowServer") == 0;
}
template<typename Family, size_t N>
constexpr bool supportsFamily(bool windowServer, Family query, const Family (&allowed)[N],
                              Family apple4, Family apple7) {
    if (windowServer && query >= apple4 && query <= apple7) return false;
    for (Family family : allowed) if (family == query) return true;
    return false;
}
// Legacy iOS feature sets are delegated to the same process-sensitive
// family policy, not independently advertised. Desktop sets are unchanged.
template<class Query>
constexpr bool supportsFeatureSet(uint64_t set, Query family) {
    constexpr uint8_t apple[] = {1,2,1,2,3,1,2,3,1,2,3,4,1,2,3,4,5};
    if (set < sizeof(apple)) return family(1000 + apple[set]);
    return set >= 10000 && set <= 10005;
}
constexpr bool supportsXR10(bool windowServer) { return !windowServer; }
}
