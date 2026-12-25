// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026 chenyuhao0628 and contributors.
// Portions derived from onepluspad-2pro-macos: Copyright (c) 2026 yzddMr6 and contributors.
// Adapted from Legion 63bb0b66 patch 07. See ../LICENSES/legion-y700-gen4-macos.txt.
// Included in NativeUfs.cpp after the persistent store and boot guard.
#include "EspInterface.h"

static uint64_t gEspDeadline;
static uint32_t gEspEpoch, gEspGrantEpoch, gEspInFlight;
static bool gEspAsleep, gEspBusy, gEspPowerSeen, gEspDataOn;
static Y700EspFacts gEspFacts;
static bool (*gEspNotify)(void);
static const volatile uint32_t *gEspPersist;
static thread_call_t gEspExpiry, gEspNotice;
static unsigned gEspAttempts;
static boot_guard_state gEspHandoff;
static bool gEspAnnounced, gEspDispatching, gEspDirty;

static bool espReady()
{
  return layoutReady() && gHost.ready && !gHost.down && gAllowedEsp.first >= 6000000 &&
         !__atomic_load_n(&gEspAsleep, __ATOMIC_ACQUIRE);
}

static void espRevoke()
{
  __atomic_fetch_add(&gEspEpoch, 1U, __ATOMIC_ACQ_REL);
  __atomic_store_n(&gEspDeadline, 0ULL, __ATOMIC_RELEASE);
}

// May be called with a storage lock held. The worker re-reads access state
// after the fault. Its scheduling cannot replace the actual expiry timer.
static void espTransportFailure()
{
  espRevoke();
  if (gEspNotice) thread_call_enter(gEspNotice);
}

static void espSleep()
{
  __atomic_store_n(&gEspAsleep, true, __ATOMIC_RELEASE);
  espTransportFailure();
}

static void espWake()
{
  __atomic_store_n(&gEspPowerSeen, true, __ATOMIC_RELEASE);
  __atomic_store_n(&gEspAsleep, false, __ATOMIC_RELEASE);
}

// Data normally goes off before UFS. The system can cancel at this point,
// without ever calling the parent's off method. A parent wake alone also
// cannot authorize writes while the Data child is still held.
extern "C" void native_ufs_esp_data_power(int on)
{
  __atomic_store_n(&gEspDataOn, on != 0, __ATOMIC_RELEASE);
  if (!on) espTransportFailure();
}

static bool espStoreHealthy()
{
  const auto *state = __atomic_load_n(&gEspPersist, __ATOMIC_ACQUIRE);
  return state && __atomic_load_n(state, __ATOMIC_ACQUIRE) == 2 && storeMode() == 2 &&
         __atomic_load_n(&gEspDataOn, __ATOMIC_ACQUIRE);
}

extern "C" int native_ufs_esp_rw_active(void)
{
  const uint32_t generation = __atomic_load_n(&gEspGrantEpoch, __ATOMIC_ACQUIRE);
  const uint64_t deadline = __atomic_load_n(&gEspDeadline, __ATOMIC_ACQUIRE);
  if (!deadline) return 0;
  if (!espReady() || !espStoreHealthy()) {
    espTransportFailure();
    return 0;
  }
  return mach_absolute_time() < deadline &&
         generation == __atomic_load_n(&gEspEpoch, __ATOMIC_ACQUIRE) ? int(generation) : 0;
}

extern "C" int native_ufs_esp_info(Y700EspFacts *facts)
{
  if (!facts || !espReady() || !gEspFacts.count) return 0;
  *facts = gEspFacts;
  return 1;
}

extern "C" void native_ufs_esp_set_notify(bool (*fn)(void), const volatile uint32_t *persistState)
{
  __atomic_store_n(&gEspNotify, fn, __ATOMIC_RELEASE);
  __atomic_store_n(&gEspPersist, persistState, __ATOMIC_RELEASE);
  if (!fn || !persistState) espTransportFailure();
}

// A renewal must not disturb an already mounted writable IOMedia. Coalesce
// concurrent timer, sleep and sysctl transitions without holding a lock while
// messageClients calls back into reportWriteProtection.
static void espRefresh()
{
  __atomic_store_n(&gEspDirty, true, __ATOMIC_SEQ_CST);
  do {
    if (__atomic_exchange_n(&gEspDispatching, true, __ATOMIC_SEQ_CST)) return;
    __atomic_store_n(&gEspDirty, false, __ATOMIC_SEQ_CST);
    const bool writable = native_ufs_esp_rw_active();
    if (writable != gEspAnnounced) {
      gEspAnnounced = writable;
      gEspAttempts = 3;
    }
    if (gEspAttempts) {
      auto *fn = __atomic_load_n(&gEspNotify, __ATOMIC_ACQUIRE);
      if (!fn || fn()) gEspAttempts = 0;
      else if (--gEspAttempts && gEspNotice) {
        uint64_t retry = 0;
        clock_interval_to_deadline(100, kMillisecondScale, &retry);
        thread_call_enter_delayed(gEspNotice, retry);
      }
    }
    __atomic_store_n(&gEspDispatching, false, __ATOMIC_SEQ_CST);
  } while (__atomic_load_n(&gEspDirty, __ATOMIC_SEQ_CST));
}

static void espExpiry(thread_call_param_t, thread_call_param_t)
{
  espRefresh();
}

static bool espSpan(uint64_t rel, uint32_t blocks)
{
  if (!espReady()) {
    if (__atomic_load_n(&gEspDeadline, __ATOMIC_ACQUIRE)) espTransportFailure();
    return false;
  }
  return blocks && blocks <= kXferMax / 4096 &&
         rel < gEspFacts.count && blocks <= gEspFacts.count - rel;
}

extern "C" int native_ufs_esp_read(uint64_t rel, uint32_t blocks, void *dst)
{
  if (!dst || !espSpan(rel, blocks)) return 0;
  __atomic_fetch_add(&gEspInFlight, 1U, __ATOMIC_ACQ_REL);
  const bool ok = hostRead4k(0, gAllowedEsp.first + rel, blocks, dst) == kIOReturnSuccess;
  if (!ok) espTransportFailure();
  __atomic_fetch_sub(&gEspInFlight, 1U, __ATOMIC_ACQ_REL);
  return ok;
}

extern "C" int native_ufs_esp_write(uint64_t rel, uint32_t blocks, const void *src, int lease)
{
  if (!src || !lease || !espSpan(rel, blocks)) return 0;
  // A transport may still be waiting for its UFS slot when revoked. Do not
  // issue a different grant until the previous generation's commands drain.
  __atomic_fetch_add(&gEspInFlight, 1U, __ATOMIC_ACQ_REL);
  int result = 0;
  if (native_ufs_esp_rw_active() == lease) {
    result = hostWrite4k(0, gAllowedEsp.first + rel, blocks, src, true) == kIOReturnSuccess ? 1 : -1;
    if (result < 0) espTransportFailure();
  }
  __atomic_fetch_sub(&gEspInFlight, 1U, __ATOMIC_ACQ_REL);
  return result;
}

extern "C" int native_ufs_esp_sync(void)
{
  // Do not silently skip a flush if the lease expired after a successful write.
  __atomic_fetch_add(&gEspInFlight, 1U, __ATOMIC_ACQ_REL);
  const bool ok = espReady() && hostSyncCache() == kIOReturnSuccess;
  if (!ok) espTransportFailure();
  __atomic_fetch_sub(&gEspInFlight, 1U, __ATOMIC_ACQ_REL);
  return ok;
}

// Re-read both GPT copies before every grant or renewal. Use private scratch
// to avoid contention with NativeRamBlock's independent post-open checks.
static bool espTablesMatch(uint8_t *scratch)
{
  const uint32_t count = gStoreGeometry.entryCount;
  const uint32_t blocks = (count * 128 + 4095) / 4096;
  const uint64_t rear = gAllowedData.last + 5;
  if (!scratch || count < 19 || count > 128 || blocks > 4) return false;
  uint8_t guid[16];
  for (unsigned i = 0; i < 2; ++i) {
    const uint64_t at = i ? rear : 1;
    if (hostRead4k(0, at, 1, scratch) != kIOReturnSuccess ||
        memcmp(scratch, "EFI PART", 8) || le32(scratch + 8) != 0x10000 || le32(scratch + 12) != 92 ||
        rootCrc32(scratch, 92, true) != le32(scratch + 16) || le32(scratch + 20) ||
        le64(scratch + 24) != at || le64(scratch + 32) != (i ? 1 : rear) ||
        le64(scratch + 40) != 6 || le64(scratch + 48) != gAllowedData.last ||
        le32(scratch + 80) != count || le32(scratch + 84) != 128 ||
        le32(scratch + 88) != gStoreGeometry.entriesCrc) return false;
    const uint64_t entries = le64(scratch + 72);
    if (!i) {
      if (le32(scratch + 16) != gStoreGeometry.headerCrc || entries != 2) return false;
      memcpy(guid, scratch + 56, sizeof(guid));
    } else if (memcmp(guid, scratch + 56, sizeof(guid)) || entries <= gAllowedData.last || entries > rear - blocks) return false;
    if (hostRead4k(0, entries, blocks, scratch) != kIOReturnSuccess ||
        rootCrc32(scratch, count * 128) != gStoreGeometry.entriesCrc) return false;
  }
  return true;
}

static bool espVerifyGpt()
{
  auto *table = static_cast<uint8_t *>(IOMalloc(4 * 4096));
  const bool ok = espTablesMatch(table);
  if (table) IOFree(table, 4 * 4096);
  return ok;
}

// A boot loader can recover using a single readable slot. An updater cannot:
// the surviving older slot might describe a primary boot before a fallback.
static bool espHandoff(boot_guard_state &latest)
{
  boot_guard_state slots[2] = {};
  uint8_t record[BOOT_GUARD_RECORD_BYTES], canonical[BOOT_GUARD_RECORD_BYTES];
  for (unsigned i = 0; i < 2; ++i) {
    slots[i].slot = int(i);
    if (!native_ufs_nvram_read(i, record) ||
        !boot_guard_decode(record, &slots[i].g, &slots[i].sequence)) return false;
    // boot_guard_store starts at slot 0, sequence 1 on the installer's
    // zeroed partition and alternates, including UINT32_MAX -> 0. A swapped
    // pair or noncanonical reserved bytes cannot attest a normal handoff.
    if ((slots[i].sequence & 1U) != 1U-i) return false;
    boot_guard_encode(&slots[i].g, slots[i].sequence, canonical);
    if (memcmp(canonical, record, sizeof(record))) return false;
  }
  const unsigned index = slots[0].sequence == slots[1].sequence + 1U ? 0 : 1;
  const auto &before = slots[1-index];
  const auto &after = slots[index];
  if (after.sequence != before.sequence + 1U || after.g.launcher ||
      after.g.linux_os != before.g.linux_os || before.g.macos == BOOT_GUARD_CAP ||
      after.g.macos != before.g.macos + 1U) return false;
  // DarwinLoader.c calls boot_darwin_record_attempt immediately before exit.
  // The first primary load may fail before exit and immediately use PREV.
  // Once the threshold is hit DarwinLoader no longer tries the primary.
  static_assert(BOOT_GUARD_MAX_ATTEMPTS == 2, "review Darwin fallback policy");
  const bool priorValid = before.g.macos == 0 ? before.g.boot_bin == 0 :
                          before.g.boot_bin == 2 || (before.g.macos == 1 && before.g.boot_bin == 1);
  if (!priorValid || (after.g.boot_bin != 2 && !(after.g.macos == 1 && after.g.boot_bin == 1))) return false;
  latest = after;
  return true;
}

static bool espClearedSinceHandoff()
{
  uint8_t expected[BOOT_GUARD_RECORD_BYTES], record[BOOT_GUARD_RECORD_BYTES];
  const boot_guard empty = {};
  const unsigned slot = unsigned(gEspHandoff.slot);
  boot_guard_encode(&gEspHandoff.g, gEspHandoff.sequence, expected);
  if (slot > 1 || !native_ufs_nvram_read(slot, record) || memcmp(expected, record, sizeof(record))) return false;
  boot_guard_encode(&empty, gEspHandoff.sequence + 1U, expected);
  return native_ufs_nvram_read(1-slot, record) && !memcmp(expected, record, sizeof(record));
}

static int espGrant(int seconds, bool renewal, uint32_t epoch)
{
  if (seconds < (renewal ? 1 : 0) || seconds > 180) return EINVAL;
  if (!seconds) {
    espRevoke();
    return 0;
  }
  if (!NATIVE_UFS_DATA_WRITES || !espStoreHealthy() || !espReady() || !gEspExpiry || !gEspNotice ||
      __atomic_load_n(&gPowerJoin, __ATOMIC_ACQUIRE) != 1 || !__atomic_load_n(&gEspPowerSeen, __ATOMIC_ACQUIRE) ||
      !gEspFacts.guardValid || !__atomic_load_n(&gEspNotify, __ATOMIC_ACQUIRE)) return ENXIO;
  if (__atomic_exchange_n(&gEspBusy, true, __ATOMIC_ACQ_REL)) return EBUSY;
  // Separate fresh grants from renewals. Checking remaining time in userland
  // cannot prevent a suspend or expiry before this syscall actually executes.
  if (epoch != __atomic_load_n(&gEspEpoch, __ATOMIC_ACQUIRE) ||
      renewal != bool(native_ufs_esp_rw_active()) ||
      (!renewal && __atomic_load_n(&gEspInFlight, __ATOMIC_ACQUIRE))) {
    __atomic_store_n(&gEspBusy, false, __ATOMIC_RELEASE);
    return renewal ? ENXIO : EBUSY;
  }
  if (!renewal) {
    // If an expiry or sleep notification is still queued, deliver RO before
    // re-arming the timer. A pending callback will recheck the live state.
    espRefresh();
    if (__atomic_load_n(&gEspDispatching, __ATOMIC_SEQ_CST)) {
      __atomic_store_n(&gEspBusy, false, __ATOMIC_RELEASE);
      return EBUSY;
    }
    const uint32_t next = epoch == UINT32_MAX ? 1U : epoch + 1U;
    if (!__atomic_compare_exchange_n(&gEspEpoch, &epoch, next, false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
      __atomic_store_n(&gEspBusy, false, __ATOMIC_RELEASE);
      return EIO;
    }
    epoch = next;
  }
  bool ok = espVerifyGpt() && espClearedSinceHandoff();
  uint64_t deadline = 0;
  if (ok) clock_interval_to_deadline(uint32_t(seconds), kSecondScale, &deadline);
  if (renewal && !native_ufs_esp_rw_active()) { deadline = 0; ok = false; }
  __atomic_store_n(&gEspGrantEpoch, epoch, __ATOMIC_RELEASE);
  __atomic_store_n(&gEspDeadline, deadline, __ATOMIC_RELEASE);
  const bool changed = epoch != __atomic_load_n(&gEspEpoch, __ATOMIC_ACQUIRE) || !espReady() || !espStoreHealthy();
  if (changed) __atomic_store_n(&gEspDeadline, 0ULL, __ATOMIC_RELEASE);
  else if (deadline) thread_call_enter_delayed(gEspExpiry, deadline);
  __atomic_store_n(&gEspBusy, false, __ATOMIC_RELEASE);
  return ok && !changed ? 0 : EIO;
}

static int sysctlEspRwLease(struct sysctl_oid *oidp, void *, int renewal, struct sysctl_req *req)
{
  const uint32_t epoch = __atomic_load_n(&gEspEpoch, __ATOMIC_ACQUIRE);
  int rem = 0;
  const uint64_t dl = __atomic_load_n(&gEspDeadline, __ATOMIC_ACQUIRE);
  const uint64_t now = mach_absolute_time();
  if (dl > now && native_ufs_esp_rw_active()) {
    uint64_t ns = 0;
    absolutetime_to_nanoseconds(dl - now, &ns);
    rem = int((ns + 999999999ULL) / 1000000000ULL);
  }
  const int err = sysctl_handle_int(oidp, &rem, 0, req);
  if (err || !req->newptr) return err;
  const int status = espGrant(rem, renewal != 0, epoch);
  espRefresh();
  return status;
}

static void espRegisterControl(struct sysctl_oid &oid, bool renewal)
{
  oid.oid_parent = &sysctl__machdep_children;
  oid.oid_number = OID_AUTO;
  // XNU enforces root-only writes when CTLFLAG_ANYBODY is absent.
  oid.oid_kind = int(CTLTYPE_INT | CTLFLAG_RW | CTLFLAG_LOCKED | CTLFLAG_OID2);
  oid.oid_arg2 = renewal ? 1 : 0;
  oid.oid_name = renewal ? "elden_esp_rw_renew" : "elden_esp_rw_lease";
  oid.oid_handler = sysctlEspRwLease;
  oid.oid_fmt = "I";
  oid.oid_descr = renewal ? "Renew active macos_esp lease only (1..180s)" :
                            "Root-only macos_esp write lease, seconds (0=RO, 1..180=RW)";
  oid.oid_version = SYSCTL_OID_VERSION;
  sysctl_register_oid(&oid);
}

static void registerEspRwLease()
{
  static struct sysctl_oid grant, renew;
  if (grant.oid_name || !espReady() || !espVerifyGpt()) return;
  const bool valid = espHandoff(gEspHandoff);
  gEspFacts = {gAllowedEsp.first, gAllowedEsp.last - gAllowedEsp.first + 1,
               gAllowedNvram.first, gAllowedNvram.last - gAllowedNvram.first + 1,
               gAllowedData.first, gAllowedData.last - gAllowedData.first + 1,
               unsigned(valid), gEspHandoff.g.boot_bin, gEspHandoff.g.macos};
  gEspExpiry = thread_call_allocate_with_priority(espExpiry, nullptr, THREAD_CALL_PRIORITY_KERNEL);
  gEspNotice = thread_call_allocate_with_priority(espExpiry, nullptr, THREAD_CALL_PRIORITY_KERNEL);
  espRegisterControl(renew, true);
  espRegisterControl(grant, false);
}
