/* SPDX-License-Identifier: BSD-2-Clause-Patent */
/* Copyright (c) 2026 yzddMr6 and contributors. All rights reserved.
 * Origin: yzddmr6/onepluspad-2pro-macos@6e349ce1d25dc27604eb2e43131aec78fae0f49e (Nt36536Protocol.h)
 * Origin: yzddmr6/onepluspad-2pro-macos@9ba6be7d159a7f8611ff5d8bcb624494ca789f85 (nvt_wdt_fw_recovery) */
#pragma once
#include <stdint.h>

/* NT36536 report with or without the pen tail. Only the first 65 bytes share a checksum. */
#define NT36536_TOUCH_BYTES 65u
#define NT36536_FRAME_BYTES 120u
#define NT36536_WATCHDOG_REPORTS 4u

static inline int nt36536_complete_report(unsigned length)
{
    return length == NT36536_TOUCH_BYTES || length == NT36536_FRAME_BYTES;
}

static inline int nt36536_watchdog_report(const uint8_t *report, unsigned length)
{
    if (!report || !nt36536_complete_report(length)) return 0;
    for (unsigned i = 0; i < 6; ++i)
        if (report[i] != 0xfd && report[i] != 0xfe) return 0;
    return 1;
}

/* yzddmr6/linux-sm8750@e87020348141 drivers/input/touchscreen/nt36536/nt36536.c:892-898, 1006. */
static inline int nt36536_touch_checksum_ok(const uint8_t *report, unsigned length)
{
    uint8_t sum = 0;
    if (!report || !nt36536_complete_report(length)) return 0;
    for (unsigned i = 0; i < NT36536_TOUCH_BYTES; ++i) sum = (uint8_t)(sum + report[i]);
    return !sum;
}
