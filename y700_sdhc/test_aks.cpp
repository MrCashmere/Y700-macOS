// SPDX-License-Identifier: BSD-2-Clause-Patent
#include <assert.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

// Mock state for testing aks_unlock.cpp on host.
static bool gLocked = true;
static bool gBeenUnlocked = false;
static bool gUserHasEmptyPassword = true;
static int gUnlockCalls = 0;
static int gShadowReads = 0;

extern "C" {
int32_t y700_aks_raw_device_unlock(void *, bool withPassword) {
    ++gUnlockCalls;
    if (withPassword) {
        gLocked = false;
        gBeenUnlocked = true;
        return 0;
    }
    return gLocked ? static_cast<int32_t>(0xe00002e2u) : 0;
}

bool y700_aks_raw_device_bag_user(uint64_t bag, uint32_t *uid) {
    if (static_cast<int32_t>(bag) == -3) {
        *uid = 501;
        return true;
    }
    return false;
}

bool y700_aks_read_shadow_hash(uint32_t uid, void *hash) {
    ++gShadowReads;
    if (uid != 501) return false;
    memset(hash, 0x5a, 168);
    return true;
}

bool y700_aks_password_matches(const uint8_t *, size_t len, const void *) {
    return len == 0 && gUserHasEmptyPassword;
}

void IOLog(const char *, ...) {}

int32_t y700_aks_unlock_device(void *dev, uint64_t len, uint64_t bag);
}

int main() {
    // 1. Empty password account while locked: len == 0 unlocks & sets beenUnlocked!
    gLocked = true; gBeenUnlocked = false; gUserHasEmptyPassword = true; gShadowReads = 0;
    assert(y700_aks_unlock_device(nullptr, 0, static_cast<uint64_t>(-3)) == 0);
    assert(!gLocked && gBeenUnlocked && gShadowReads == 1);

    // 2. Already unlocked: len == 0 succeeds immediately without touching ShadowHash!
    gShadowReads = 0;
    assert(y700_aks_unlock_device(nullptr, 0, static_cast<uint64_t>(-3)) == 0);
    assert(!gLocked && gShadowReads == 0);

    // 3. Password-protected account while locked: len == 0 MUST fail kIOReturnNotPermitted!
    gLocked = true; gBeenUnlocked = false; gUserHasEmptyPassword = false; gShadowReads = 0;
    assert(y700_aks_unlock_device(nullptr, 0, static_cast<uint64_t>(-3)) == static_cast<int32_t>(0xe00002e2u));
    assert(gLocked && !gBeenUnlocked && gShadowReads == 1);

    // 4. Non-empty password (already verified by caller): unlocks directly!
    gShadowReads = 0;
    assert(y700_aks_unlock_device(nullptr, 6, static_cast<uint64_t>(-3)) == 0);
    assert(!gLocked && gBeenUnlocked && gShadowReads == 0);

    puts("PASS test_aks: empty-password unlock, already-unlocked fast path, password-protected guard, and non-empty unlock");
    return 0;
}
