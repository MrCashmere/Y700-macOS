// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
struct Y700EspFacts {
  uint64_t first, count, nvram, nvramCount, macos, macosCount;
  uint32_t guardValid, bootAttempts, macosAttempts;
};
extern "C" {
int native_ufs_esp_info(Y700EspFacts *facts);
// Zero while protected, otherwise a stable token until revoke or expiry.
int native_ufs_esp_rw_active(void);
void native_ufs_esp_data_power(int on);
void native_ufs_esp_set_notify(bool (*fn)(void), const volatile uint32_t *persistState);
int native_ufs_esp_read(uint64_t relLba, uint32_t blocks, void *dst);
// 1 completed, 0 rejected before transport, -1 transport failure (revoked).
int native_ufs_esp_write(uint64_t relLba, uint32_t blocks, const void *src, int lease);
int native_ufs_esp_sync(void);
}
