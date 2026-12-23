// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stdbool.h>
#include <stdint.h>

typedef enum { MeterUnknown, MeterInput, MeterCell } MeterSource;
typedef struct { MeterSource source; uint64_t mw; } ChargeReading;

// On TB322FU, the PD PPS path can leave the primary current sensor at
// 9-12 mA. One connector also reports ~1 V. Never substitute the adapter
// rating or infer load from the same bad sample. The cell reading is net.
// AdapterDetails may switch between "PD" and "PD PPS" on one stable
// connection. A changing description must never switch the power source.
static inline ChargeReading chargeReading(bool online, uint32_t mv, uint32_t ma,
                                          uint64_t input, int64_t cell) {
    const ChargeReading none = {MeterUnknown, 0};
    if (!online) return none;
    bool suspect = !input || mv < 3000 || ma <= 15 ||
                   (cell > 0 && (uint64_t)cell > input);
    if (!suspect) return (ChargeReading){MeterInput, input};
    if (cell > 0) return (ChargeReading){MeterCell, (uint64_t)cell};
    return none;
}
