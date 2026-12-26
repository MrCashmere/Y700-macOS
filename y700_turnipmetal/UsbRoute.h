// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stdint.h>

// Single OSNumber on ErhaiPower. No controls or charging authorizations.
// Bits 0..1 committed data port (0 = none known), 2..5 decision,
// 6..7 host observations, 8..11 version, 12..62 decision uptime in ms.
#define Y7_USB_ROUTE "Y700DataRoute"
enum {
    Y7UsbUnknown, Y7UsbChecking, Y7UsbMuxFailed, Y7UsbExpired,
    Y7UsbNone, Y7UsbPower, Y7UsbPc, Y7UsbPeripheral, Y7UsbPreferred,
    Y7UsbRole=64, Y7UsbLoan=128, Y7UsbVersion=256, Y7UsbFreshMs=15000
};

static inline uint64_t y7UsbRoute(unsigned port, unsigned reason, uint64_t ms) {
    if (ms > (UINT64_MAX >> 13)) return Y7UsbVersion;
    return (ms << 12) | Y7UsbVersion | (reason << 2) | port;
}
