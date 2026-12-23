// SPDX-License-Identifier: BSD-2-Clause-Patent
// Lenovo Legion Y700 Gen 4 (TB322FU) AppleKeyStore empty-password device keybag unlock helper.
//
// In KeyStoreStandIn.cpp, AppleKeyStoreUserClient::unlockDevice() skips ShadowHashData verification
// when password length == 0, leaving DeviceLock stuck in (fLocked=true, fBeenUnlocked=false) on
// accounts configured with an empty password (auto-login without password). That causes chronod to
// report "Has unlocked since boot: false" and redact all desktop widgets (RedactionReasons: 2).
//
// This freestanding arm64e helper preserves exact stock behavior for non-empty passwords and for
// already-unlocked grace-period checks, and when len == 0 while locked, verifies "" against the
// user's SALTED-SHA512-PBKDF2 ShadowHashData before unlocking DeviceLock and broadcasting
// kFirstUnlockMessage + kLockStateChangedMessage. Password-protected accounts fail the "" check
// and remain locked (kIOReturnNotPermitted).
#include <stddef.h>
#include <stdint.h>

#ifdef __APPLE__
#define Y700_ASM(sym) __asm__(sym)
#else
#define Y700_ASM(sym)
#endif

extern "C" {
int32_t y700_aks_raw_device_unlock(void *dev, bool withPassword)
    Y700_ASM("_y700_aks_raw_device_unlock");
bool y700_aks_raw_device_bag_user(uint64_t bag, uint32_t *uid)
    Y700_ASM("_y700_aks_raw_device_bag_user");
bool y700_aks_read_shadow_hash(uint32_t uid, void *hash)
    Y700_ASM("__ZN9erhai_aks14readShadowHashEjRNS_10ShadowHashE");
bool y700_aks_password_matches(const uint8_t *password, size_t len, const void *hash)
    Y700_ASM("__ZN9erhai_aks15passwordMatchesEPKhmRKNS_10ShadowHashE");
void IOLog(const char *fmt, ...) Y700_ASM("_IOLog");
}

namespace {
constexpr size_t kShadowHashSize = 168;  // 128 entropy + 32 salt + 8 iterations (verified 0xa8)
static bool gLoggedEmptyUnlock = false;

static void wipeBytes(uint8_t *buf, size_t n) {
    volatile uint8_t *p = buf;
    for (size_t i = 0; i < n; ++i) {
        p[i] = 0;
    }
}
}  // namespace

extern "C" int32_t y700_aks_unlock_device(void *dev, uint64_t len, uint64_t bag) {
    if (len != 0) {
        return y700_aks_raw_device_unlock(dev, true);
    }

    // First try passwordless unlock (returns 0 immediately if already unlocked / within grace period).
    const int32_t rc = y700_aks_raw_device_unlock(dev, false);
    if (rc == 0) {
        return 0;
    }

    // Device keybag is locked: check whether the user's ShadowHash genuinely matches empty password "".
    uint32_t uid = 0;
    uint8_t hash[kShadowHashSize];
    for (size_t i = 0; i < sizeof(hash); ++i) {
        hash[i] = 0;
    }
    const uint8_t emptyByte = 0;
    const bool matched = y700_aks_raw_device_bag_user(bag, &uid) &&
                         y700_aks_read_shadow_hash(uid, hash) &&
                         y700_aks_password_matches(&emptyByte, 0, hash);
    wipeBytes(hash, sizeof(hash));

    if (matched) {
        if (!gLoggedEmptyUnlock) {
            gLoggedEmptyUnlock = true;
            IOLog("Y700Aks: empty-password device keybag unlocked for uid %u\n", uid);
        }
        return y700_aks_raw_device_unlock(dev, true);
    }

    return rc;
}
