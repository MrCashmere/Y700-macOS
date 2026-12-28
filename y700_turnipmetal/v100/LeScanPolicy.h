// SPDX-License-Identifier: LicenseRef-MITNC-1.0
// FC adaptation of semantics reviewed against OnePlus v1.0.0 4c19514,
// drivers/soc/bluetooth/ErhaiBtHciShim.h (BSD-2-Clause-Patent).
#pragma once
#include <stddef.h>
#include <stdint.h>
namespace y700::bt {
// A connection-complete subscription also needs Connection Update Complete.
// Keep every other bit, including an intentionally disabled connection group.
constexpr uint8_t retainConnectionUpdate(uint8_t first) {
  constexpr uint8_t connectionComplete=1, connectionUpdateComplete=4;
  return (first & connectionComplete) ? uint8_t(first | connectionUpdateComplete) : first;
}
// 04/39's common duplicate filter is not core-0 priority. The legacy
// translation still clamps unsupported filter values in buildExtScanEnable.
constexpr uint8_t multiCoreDuplicate(const uint8_t *p,size_t len) {
  return p && len>3 ? p[3] : uint8_t(0);
}
}
