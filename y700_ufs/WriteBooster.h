// SPDX-License-Identifier: BSD-2-Clause-Patent
// Origin: chenyuhao0628/legion-y700-gen4-macos @ 0c58a093b16317806a316ee00e1ce1d38c12a14b, 07-haptics-camera-ota-ufs.patch
// Origin: https://github.com/UniXNU/ShengUfs (WriteBooster.h, BSD-2-Clause / BSD-2-Clause-Patent,
// Copyright (c) 2026 blu-sharky). Extended for Lenovo Legion Y700 Gen 4 (TB322FC / elden) with
// read-only probe mode (native-ufs-wb=2) and Hibern8/host-reset resume re-check (P-NEG-4).
//
// Standard UFS WriteBooster runtime-only flag enablement (JEDEC JESD220E/F).
// Never mutates configuration descriptors, allocation units, capacity preservation,
// write protection, or purge state. Only runtime flags 0x0e, 0x0f, 0x10 may be set
// after validating shared preserve-user-space descriptor geometry and device health.
#ifndef NATIVE_UFS_WRITE_BOOSTER_H
#define NATIVE_UFS_WRITE_BOOSTER_H

#include <stdint.h>

static constexpr uint8_t kUfsWbFlagEnable = 0x0eU;          // fWriteBoosterEn
static constexpr uint8_t kUfsWbFlagFlush = 0x0fU;           // fWriteBoosterBufferFlushEn
static constexpr uint8_t kUfsWbFlagFlushHibernate = 0x10U;  // fWriteBoosterBufferFlushDuringHibernate

static constexpr uint8_t kUfsWbAttrAvailableSize = 0x1dU;   // bAvailableWBBufferSize (0..10, 10% units)
static constexpr uint8_t kUfsWbAttrLifeTimeEst = 0x1eU;     // bWBBufferLifeTimeEst (1..10 valid, 0x0b EOL)
static constexpr uint8_t kUfsWbAttrCurrentSize = 0x1fU;     // dCurrentWBBufferSize (alloc units)

static constexpr uint32_t kUfsWbFeatureBit = 0x100U;        // dExtendedUFSFeaturesSupport bit 8
static constexpr uint32_t kUfsWbMinDeviceDescLen = 0x59U;   // 89 bytes through dNumSharedWriteBoosterBufferAllocUnits
static constexpr int kUfsWbAborted = static_cast<int> (0xe00002ebU);  // kIOReturnAborted

// Boot-arg native-ufs-wb mode:
//   0 = disabled (default kill-switch; zero UFS queries emitted)
//   1 = enable runtime-only WriteBooster flags (0x0e -> 0x10 -> 0x0f) + Hibern8/reset resume re-check
//   2 = strictly read-only probe (reads Device Descriptor, health attrs, and flags; never emits SET_FLAG)
enum class UfsWbMode : uint32_t {
  Disabled = 0,
  Enable = 1,
  Probe = 2,
};

// State values stored in UfsWbReport::state:
//   0 = not run
//   1 = skipped (unsupported / non-shared / non-preserve / unhealthy)
//   2 = enabled and verified
//   3 = transport or verification error (lastError holds status)
//   4 = disabled by boot-arg kill-switch
//   5 = read-only probe completed (healthy & eligible; zero SET_FLAG emitted)
//   6 = previously enabled, needs a fresh verification on the next wake or reset
enum : uint64_t {
  kUfsWbStateNotRun = 0,
  kUfsWbStateSkipped = 1,
  kUfsWbStateEnabled = 2,
  kUfsWbStateError = 3,
  kUfsWbStateDisabled = 4,
  kUfsWbStateProbed = 5,
  kUfsWbStateUnverified = 6,
};

static inline const char *ufsWbStateName (uint64_t state)
{
  switch (state) {
    case kUfsWbStateNotRun: return "not-run";
    case kUfsWbStateSkipped: return "skipped";
    case kUfsWbStateEnabled: return "enabled";
    case kUfsWbStateError: return "error";
    case kUfsWbStateDisabled: return "disabled";
    case kUfsWbStateProbed: return "probed";
    case kUfsWbStateUnverified: return "unverified";
    default: return "unknown";
  }
}

struct UfsWbDescriptorInfo {
  uint16_t specVersion = 0;
  uint32_t features = 0;
  uint8_t preserveUserSpace = 0;
  uint8_t bufferType = 0;
  uint32_t sharedAllocUnits = 0;
};

struct UfsWbReport {
  uint64_t state = kUfsWbStateNotRun;
  uint32_t mode = 0;
  uint16_t specVersion = 0;
  uint8_t preserveUserSpace = 0;
  uint8_t bufferType = 0;
  uint32_t descLength = 0;
  uint32_t features = 0;
  uint32_t sharedAllocUnits = 0;
  uint32_t life = 0;
  uint32_t available = 0;
  uint32_t currentAllocUnits = 0;
  uint32_t flagsBeforeMask = 0;
  uint32_t flagsAfterMask = 0;
  uint32_t flagsSetCount = 0;
  uint32_t lastError = 0;
  uint32_t resumeChecks = 0;
  uint32_t resumeKept = 0;
  uint32_t resumeRestores = 0;
  uint32_t resumeErrors = 0;
  uint32_t resumeLastMaskBefore = 0;
  uint32_t resumeLastMaskAfter = 0;
};

static inline bool ufsWbCanRecheck (const UfsWbReport &r)
{
  return r.mode == static_cast<uint32_t> (UfsWbMode::Enable) &&
         (r.state == kUfsWbStateEnabled || r.state == kUfsWbStateUnverified);
}

static inline void ufsWbInvalidate (UfsWbReport &r)
{
  r.state = kUfsWbStateUnverified;
  r.flagsAfterMask = r.resumeLastMaskBefore = r.resumeLastMaskAfter = 0;
}

static inline bool ufsWbFlagAllowed (uint8_t idn)
{
  return idn == kUfsWbFlagEnable || idn == kUfsWbFlagFlush || idn == kUfsWbFlagFlushHibernate;
}

static inline uint32_t ufsWbBe32 (const uint8_t *p)
{
  return (uint32_t (p[0]) << 24) | (uint32_t (p[1]) << 16) | (uint32_t (p[2]) << 8) | p[3];
}

// Parse and validate a UFS Device Descriptor (IDN 0x00) for WriteBooster capability.
// Returns true if the descriptor is structurally valid (length >= 0x59, IDN == 0, UFS >= 3.1 or 2.2).
static inline bool ufsWbParseDeviceDesc (const uint8_t *desc, uint32_t length, UfsWbDescriptorInfo *out)
{
  if (!desc || !out || length < kUfsWbMinDeviceDescLen || length > 255U) return false;
  if (desc[0] < kUfsWbMinDeviceDescLen || desc[0] > length || desc[1] != 0x00U) return false;
  const uint16_t version = static_cast<uint16_t> ((uint32_t (desc[0x10]) << 8) | desc[0x11]);
  if (version < 0x0310U && version != 0x0220U) return false;
  out->specVersion = version;
  out->features = ufsWbBe32 (desc + 0x4f);
  out->preserveUserSpace = desc[0x53];
  out->bufferType = desc[0x54];
  out->sharedAllocUnits = ufsWbBe32 (desc + 0x55);
  return true;
}

// Require shared buffer (type == 1), preserve-user-space enabled (preserve == 1), feature bit set, non-zero units.
static inline bool ufsWbDescriptorEligible (const UfsWbDescriptorInfo &info)
{
  return (info.features & kUfsWbFeatureBit) != 0U &&
         info.bufferType == 1U &&
         info.preserveUserSpace == 1U &&
         info.sharedAllocUnits != 0U;
}

// Health guard: lifetime estimate 1..10 (0x0b = end-of-life, 0 = unknown), available 0..10 (10% units),
// current allocation <= configured shared allocation units.
static inline bool ufsWbHealthValid (uint32_t life, uint32_t available, uint32_t current, uint32_t allocUnits)
{
  return life >= 1U && life < 0x0bU && available <= 10U && current <= allocUnits;
}

// Runtime-only WriteBooster configuration & read-only probe state machine.
// Callbacks return 0 on success or a non-zero IOReturn/error code:
//   readDeviceDesc(uint8_t *buf, uint32_t cap, uint32_t *outLen)
//   readAttr(uint8_t idn, uint32_t *val)
//   readFlag(uint8_t idn, uint32_t *val)
//   setFlag(uint8_t idn)
template <class ReadDesc, class ReadAttr, class ReadFlag, class SetFlag>
static void ufsWbConfigure (UfsWbReport &report, UfsWbMode mode,
                            ReadDesc readDeviceDesc, ReadAttr readAttr, ReadFlag readFlag, SetFlag setFlag)
{
  if (report.state != kUfsWbStateNotRun) return;
  report.mode = static_cast<uint32_t> (mode);
  if (mode == UfsWbMode::Disabled) {
    report.state = kUfsWbStateDisabled;
    return;
  }
  if (mode != UfsWbMode::Enable && mode != UfsWbMode::Probe) {
    report.mode = static_cast<uint32_t> (UfsWbMode::Disabled);
    report.state = kUfsWbStateDisabled;
    return;
  }

  report.state = kUfsWbStateSkipped;
  uint8_t desc[255] = {};
  uint32_t descLen = 0;
  int status = readDeviceDesc (desc, sizeof (desc), &descLen);
  if (status != 0) {
    report.state = kUfsWbStateError;
    report.lastError = static_cast<uint32_t> (status);
    return;
  }
  report.descLength = descLen;
  UfsWbDescriptorInfo info;
  if (!ufsWbParseDeviceDesc (desc, descLen, &info)) {
    report.state = kUfsWbStateSkipped;
    return;
  }
  report.specVersion = info.specVersion;
  report.features = info.features;
  report.bufferType = info.bufferType;
  report.sharedAllocUnits = info.sharedAllocUnits;
  report.preserveUserSpace = info.preserveUserSpace;
  if (!ufsWbDescriptorEligible (info)) {
    report.state = kUfsWbStateSkipped;
    return;
  }

  uint32_t life = 0, available = 0, current = 0;
  status = readAttr (kUfsWbAttrLifeTimeEst, &life);
  if (status == 0) status = readAttr (kUfsWbAttrAvailableSize, &available);
  if (status == 0) status = readAttr (kUfsWbAttrCurrentSize, &current);
  report.life = life;
  report.available = available;
  report.currentAllocUnits = current;
  if (status != 0) {
    report.state = kUfsWbStateError;
    report.lastError = static_cast<uint32_t> (status);
    return;
  }
  const bool healthy = ufsWbHealthValid (life, available, current, info.sharedAllocUnits);
  if (!healthy && mode != UfsWbMode::Probe) {
    report.state = kUfsWbStateSkipped;
    return;
  }

  uint32_t flags[3] = { 0, 0, 0 };
  report.flagsBeforeMask = 0;
  for (unsigned i = 0; i < 3; ++i) {
    status = readFlag (static_cast<uint8_t> (kUfsWbFlagEnable + i), &flags[i]);
    if (status != 0 || flags[i] > 1U) {
      report.state = kUfsWbStateError;
      report.lastError = status != 0 ? static_cast<uint32_t> (status) : 0xe00002bcU;
      return;
    }
    if (flags[i]) report.flagsBeforeMask |= (1U << i);
  }
  report.flagsAfterMask = report.flagsBeforeMask;

  // Read-only probe mode stops here: never emits SET_FLAG.
  if (mode == UfsWbMode::Probe) {
    report.state = healthy ? kUfsWbStateProbed : kUfsWbStateSkipped;
    return;
  }

  // Follow Linux enable -> flush-during-hibernate -> explicit-flush ordering.
  // Existing true flags are preserved; no CLEAR_FLAG or WRITE_DESCRIPTOR is ever emitted.
  static constexpr unsigned kOrder[3] = { 0, 2, 1 };
  for (unsigned n = 0; n < 3; ++n) {
    const unsigned i = kOrder[n];
    if (flags[i]) continue;
    const uint8_t idn = static_cast<uint8_t> (kUfsWbFlagEnable + i);
    if (!ufsWbFlagAllowed (idn)) {
      report.state = kUfsWbStateError;
      report.lastError = 0xe00002c2U;
      return;
    }
    status = setFlag (idn);
    if (status == 0) {
      ++report.flagsSetCount;
      status = readFlag (idn, &flags[i]);
    }
    if (status != 0 || flags[i] != 1U) {
      report.state = kUfsWbStateError;
      report.lastError = status != 0 ? static_cast<uint32_t> (status) : 0xe00002bcU;
      return;
    }
    report.flagsAfterMask |= (1U << i);
  }

  // A disabled buffer may report 0 before enable; re-read current allocation size after enable.
  status = readAttr (kUfsWbAttrCurrentSize, &current);
  report.currentAllocUnits = current;
  if (status != 0 || current == 0U || current > info.sharedAllocUnits) {
    report.state = kUfsWbStateError;
    report.lastError = status != 0 ? static_cast<uint32_t> (status) : 0xe00002bcU;
    return;
  }
  report.state = kUfsWbStateEnabled;
}

// Re-check and cleanly restore WriteBooster runtime flags after Hibern8 wake or host reset (P-NEG-4).
// Fast path: when all 3 runtime flags remained 1 across sleep, emits only 3 read-only READ_FLAG queries.
// If any volatile flag dropped, re-verifies device health and re-sets only missing flags in 0x0e -> 0x10 -> 0x0f order.
// Strictly non-fatal: returns false on error/skip so callers always release the I/O queue without risking APFS hang.
template <class ReadAttr, class ReadFlag, class SetFlag>
static bool ufsWbResumeCheck (UfsWbReport &report, ReadAttr readAttr, ReadFlag readFlag, SetFlag setFlag)
{
  if (!ufsWbCanRecheck (report)) return true;

  const bool verified = report.state == kUfsWbStateEnabled;
  ufsWbInvalidate (report);
  ++report.resumeChecks;
  uint32_t flags[3] = { 0, 0, 0 };
  uint32_t beforeMask = 0;
  for (unsigned i = 0; i < 3; ++i) {
    const uint8_t idn = static_cast<uint8_t> (kUfsWbFlagEnable + i);
    const int status = readFlag (idn, &flags[i]);
    if (status != 0 || flags[i] > 1U) {
      ++report.resumeErrors;
      report.lastError = status != 0 ? static_cast<uint32_t> (status) : 0xe00002bcU;
      return false;
    }
    if (flags[i]) beforeMask |= (1U << i);
  }
  report.resumeLastMaskBefore = beforeMask;
  report.resumeLastMaskAfter = beforeMask;
  report.flagsAfterMask = beforeMask;
  if (beforeMask == 0x7U && verified) {
    report.state = kUfsWbStateEnabled;
    ++report.resumeKept;
    return true;
  }

  // Revalidate after a failed readback even if every flag is now set.
  uint32_t life = 0, available = 0, current = 0;
  int status = readAttr (kUfsWbAttrLifeTimeEst, &life);
  if (status == 0) status = readAttr (kUfsWbAttrAvailableSize, &available);
  if (status == 0) status = readAttr (kUfsWbAttrCurrentSize, &current);
  if (status != 0) {
    ++report.resumeErrors;
    report.lastError = static_cast<uint32_t> (status);
    return false;
  }
  report.life = life;
  report.available = available;
  report.currentAllocUnits = current;
  if (!ufsWbHealthValid (life, available, current, report.sharedAllocUnits)) {
    report.state = kUfsWbStateSkipped;
    return false;
  }
  if (beforeMask == 0x7U) {
    if (!current) {
      ++report.resumeErrors;
      report.lastError = 0xe00002bcU;
      return false;
    }
    report.state = kUfsWbStateEnabled;
    ++report.resumeKept;
    return true;
  }

  uint32_t afterMask = beforeMask;
  static constexpr unsigned kOrder[3] = { 0, 2, 1 };
  for (unsigned n = 0; n < 3; ++n) {
    const unsigned i = kOrder[n];
    if (flags[i]) continue;
    const uint8_t idn = static_cast<uint8_t> (kUfsWbFlagEnable + i);
    if (!ufsWbFlagAllowed (idn)) {
      ++report.resumeErrors;
      report.lastError = 0xe00002c2U;
      return false;
    }
    status = setFlag (idn);
    if (status == 0) {
      ++report.flagsSetCount;
      status = readFlag (idn, &flags[i]);
    }
    if (status != 0 || flags[i] != 1U) {
      ++report.resumeErrors;
      report.lastError = status != 0 ? static_cast<uint32_t> (status) : 0xe00002bcU;
      report.resumeLastMaskAfter = afterMask;
      report.flagsAfterMask = afterMask;
      return false;
    }
    afterMask |= (1U << i);
  }

  status = readAttr (kUfsWbAttrCurrentSize, &current);
  report.currentAllocUnits = current;
  report.resumeLastMaskAfter = afterMask;
  report.flagsAfterMask = afterMask;
  if (status != 0 || current == 0U || current > report.sharedAllocUnits) {
    ++report.resumeErrors;
    report.lastError = status != 0 ? static_cast<uint32_t> (status) : 0xe00002bcU;
    return false;
  }
  report.state = kUfsWbStateEnabled;
  ++report.resumeRestores;
  return true;
}

// State and pending reset share one atomic. The final compare/exchange either
// sees the reset or returns ownership to the next caller, never both.
struct UfsWbResumeSync {
  enum : uint32_t { Idle, Checking, Pending };
  uint32_t state = Idle;
  bool interrupted () const { return __atomic_load_n (&state, __ATOMIC_SEQ_CST) == Pending; }
};

static inline bool ufsWbNotifyIfResumeBusy (UfsWbResumeSync &sync)
{
  uint32_t expected = UfsWbResumeSync::Checking;
  if (__atomic_compare_exchange_n (&sync.state, &expected, UfsWbResumeSync::Pending, false,
                                   __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST)) return true;
  return expected == UfsWbResumeSync::Pending;
}

template <class LoadReport, class CommitReport, class ReadAttr, class ReadFlag, class SetFlag>
static bool ufsWbRunSerializedResume (UfsWbResumeSync &sync, LoadReport loadReport, CommitReport commitReport,
                                      ReadAttr readAttr, ReadFlag readFlag, SetFlag setFlag,
                                      UfsWbReport *outSnapshot = nullptr)
{
  using Sync = UfsWbResumeSync;
  do {
    uint32_t expected = Sync::Idle;
    if (__atomic_compare_exchange_n (&sync.state, &expected, Sync::Checking, false,
                                     __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST)) break;
    if (ufsWbNotifyIfResumeBusy (sync)) return false;
  } while (true);
  UfsWbReport local = loadReport ();
  const bool ran = ufsWbCanRecheck (local);
  for (unsigned pass = 0; pass < 2; ++pass) {
    if (ufsWbCanRecheck (local)) {
      // Do not issue another SET based on pre-reset health or flag reads.
      (void) ufsWbResumeCheck (local, readAttr, readFlag, [&] (uint8_t id) -> int {
        return sync.interrupted () ? kUfsWbAborted : setFlag (id);
      });
      if (sync.interrupted () && ufsWbCanRecheck (local)) ufsWbInvalidate (local);
      commitReport (local);
    }
    uint32_t expected = Sync::Checking;
    if (__atomic_compare_exchange_n (&sync.state, &expected, Sync::Idle, false,
                                     __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST)) break;
    // A reset may also have arrived during publication. Always require a
    // fresh health and allocation check, even if all three flags survived.
    if (ufsWbCanRecheck (local)) ufsWbInvalidate (local);
    if (pass || !ufsWbCanRecheck (local)) {
      if (ufsWbCanRecheck (local)) commitReport (local);
      __atomic_store_n (&sync.state, Sync::Idle, __ATOMIC_SEQ_CST);
      break;
    }
    __atomic_store_n (&sync.state, Sync::Checking, __ATOMIC_SEQ_CST);
  }
  if (outSnapshot) *outSnapshot = local;
  return ran;
}

#endif
