// SPDX-License-Identifier: BSD-2-Clause-Patent
// Origin: https://github.com/yzddmr6/onepluspad-2pro-macos commit 3f00ed5f62d8b6eec98f1c7ca7974f389bcbe0ec
// Copyright (c) 2026 yzddmr6 and contributors.
// The kernel's RPMh transport on the application processor's DRV-2 (osfmk/arm64/sm8750_rpmh.c).
#pragma once
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif
struct sm8750_rpmh_cmd {
    uint32_t addr, data, wait;
};
// State 0 (active) waits for the resource; 2 (sleep) only updates the cache the suspend flushes.
int sm8750_rpmh_write_batch(uint32_t state, const struct sm8750_rpmh_cmd *cmds, uint32_t count);
#ifdef __cplusplus
}
#endif
