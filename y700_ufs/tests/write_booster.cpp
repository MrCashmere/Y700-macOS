// SPDX-License-Identifier: BSD-2-Clause-Patent
// Origin: chenyuhao0628/legion-y700-gen4-macos @ 0c58a093b16317806a316ee00e1ce1d38c12a14b, 07-haptics-camera-ota-ufs.patch
// Host ASan+UBSan unit tests for UFS WriteBooster (WriteBooster.h), READ_DESCRIPTOR / SET_FLAG
// UPIU framing & response parsing (RootCommands.h), and Hibern8 resume re-check (P-NEG-4).
#ifndef NATIVE_UFS_DATA_WRITES
#define NATIVE_UFS_DATA_WRITES 1
#endif
#include <atomic>
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <thread>
#include <vector>

#include "RootDiagnostics.h"
#include "RootUnmap.h"
#include "TransferPoll.h"
#include "UfsAsyncQueue.h"
#include "WriteBooster.h"

namespace {

static std::vector<uint8_t> makeDeviceDesc (uint16_t spec, uint32_t features, uint8_t preserve,
                                            uint8_t type, uint32_t units, uint8_t totalLen = 0x59)
{
  assert (totalLen >= 0x59);
  std::vector<uint8_t> d (totalLen, 0);
  d[0] = totalLen;
  d[1] = 0x00;
  d[0x10] = static_cast<uint8_t> (spec >> 8);
  d[0x11] = static_cast<uint8_t> (spec & 0xff);
  d[0x4f] = static_cast<uint8_t> (features >> 24);
  d[0x50] = static_cast<uint8_t> (features >> 16);
  d[0x51] = static_cast<uint8_t> (features >> 8);
  d[0x52] = static_cast<uint8_t> (features);
  d[0x53] = preserve;
  d[0x54] = type;
  d[0x55] = static_cast<uint8_t> (units >> 24);
  d[0x56] = static_cast<uint8_t> (units >> 16);
  d[0x57] = static_cast<uint8_t> (units >> 8);
  d[0x58] = static_cast<uint8_t> (units);
  return d;
}

void testWriteBoosterStateMachine ()
{
  // 1. Flag whitelist: strictly runtime flags 0x0e, 0x0f, 0x10.
  for (unsigned idn = 0; idn < 256; ++idn) {
    const bool expected = (idn == 0x0e || idn == 0x0f || idn == 0x10);
    assert (ufsWbFlagAllowed (static_cast<uint8_t> (idn)) == expected);
  }

  // 2. Descriptor parsing & eligibility (UFS 2.2 / 3.1 / 4.0 / 4.1 including extended >89B descriptors).
  {
    auto d41 = makeDeviceDesc (0x0410, 0x100, 1, 1, 1024, 0x62);
    UfsWbDescriptorInfo info;
    assert (ufsWbParseDeviceDesc (d41.data (), static_cast<uint32_t> (d41.size ()), &info));
    assert (info.specVersion == 0x0410 && info.features == 0x100 && info.preserveUserSpace == 1 &&
            info.bufferType == 1 && info.sharedAllocUnits == 1024);
    assert (ufsWbDescriptorEligible (info));

    auto d22 = makeDeviceDesc (0x0220, 0x100, 1, 1, 64);
    assert (ufsWbParseDeviceDesc (d22.data (), static_cast<uint32_t> (d22.size ()), &info));
    auto d30 = makeDeviceDesc (0x0300, 0x100, 1, 1, 64);
    assert (!ufsWbParseDeviceDesc (d30.data (), static_cast<uint32_t> (d30.size ()), &info));

    // Short descriptor, truncated bLength, length > 255, or wrong IDN rejected.
    assert (!ufsWbParseDeviceDesc (d41.data (), 0x58, &info));
    assert (!ufsWbParseDeviceDesc (d41.data (), 256, &info));
    auto trunc = d41;
    trunc[0] = 0x63;  // bLength > provided buffer length
    assert (!ufsWbParseDeviceDesc (trunc.data (), static_cast<uint32_t> (trunc.size ()), &info));
    auto badIdn = d41;
    badIdn[1] = 0x01;
    assert (!ufsWbParseDeviceDesc (badIdn.data (), static_cast<uint32_t> (badIdn.size ()), &info));

    // Ineligible geometries rejected cleanly.
    for (auto &bad : {
           makeDeviceDesc (0x0410, 0x000, 1, 1, 512),  // missing feature bit 8
           makeDeviceDesc (0x0410, 0x100, 0, 1, 512),  // preserveUserSpace != 1
           makeDeviceDesc (0x0410, 0x100, 1, 0, 512),  // dedicated LU buffer != shared (1)
           makeDeviceDesc (0x0410, 0x100, 1, 1, 0),    // zero shared alloc units
         }) {
      assert (ufsWbParseDeviceDesc (bad.data (), static_cast<uint32_t> (bad.size ()), &info));
      assert (!ufsWbDescriptorEligible (info));
    }
  }

  // 3. Health guards.
  assert (ufsWbHealthValid (1, 10, 512, 512));
  assert (ufsWbHealthValid (10, 0, 0, 512));
  assert (!ufsWbHealthValid (0, 10, 512, 512));    // unknown lifetime
  assert (!ufsWbHealthValid (0x0b, 10, 512, 512)); // EOL
  assert (!ufsWbHealthValid (5, 11, 512, 512));    // available > 10
  assert (!ufsWbHealthValid (5, 10, 513, 512));    // current > sharedAllocUnits

  // 4. Boot-arg kill-switch (mode 0) and invalid mode (> 2) emit zero UFS queries.
  for (uint32_t rawMode : { 0u, 3u, 99u }) {
    UfsWbReport report;
    unsigned calls = 0;
    ufsWbConfigure (
      report, static_cast<UfsWbMode> (rawMode),
      [&] (uint8_t *, uint32_t, uint32_t *) { ++calls; return 0; },
      [&] (uint8_t, uint32_t *) { ++calls; return 0; },
      [&] (uint8_t, uint32_t *) { ++calls; return 0; },
      [&] (uint8_t) { ++calls; return 0; });
    assert (report.state == kUfsWbStateDisabled && report.mode == 0 && calls == 0);
  }

  // 5. Read-only probe mode (native-ufs-wb=2): reads descriptor + attrs + flags, NEVER emits SET_FLAG.
  {
    auto desc = makeDeviceDesc (0x0410, 0x100, 1, 1, 512, 0x59);
    const uint32_t ablFlags[3] = { 1, 0, 1 };  // e.g. ABL left 0x0e and 0x10 set, 0x0f clear
    unsigned setCalls = 0;
    UfsWbReport report;
    ufsWbConfigure (
      report, UfsWbMode::Probe,
      [&] (uint8_t *dst, uint32_t cap, uint32_t *len) {
        assert (cap >= desc.size ());
        memcpy (dst, desc.data (), desc.size ());
        *len = static_cast<uint32_t> (desc.size ());
        return 0;
      },
      [&] (uint8_t idn, uint32_t *val) {
        if (idn == kUfsWbAttrLifeTimeEst) *val = 1;
        else if (idn == kUfsWbAttrAvailableSize) *val = 10;
        else if (idn == kUfsWbAttrCurrentSize) *val = 512;
        else assert (false);
        return 0;
      },
      [&] (uint8_t idn, uint32_t *val) {
        assert (ufsWbFlagAllowed (idn));
        *val = ablFlags[idn - kUfsWbFlagEnable];
        return 0;
      },
      [&] (uint8_t) { ++setCalls; return 0; });
    assert (report.state == kUfsWbStateProbed);
    assert (setCalls == 0 && report.flagsSetCount == 0);
    assert (report.specVersion == 0x0410 && report.sharedAllocUnits == 512 && report.currentAllocUnits == 512);
    assert (report.life == 1 && report.available == 10 && report.preserveUserSpace == 1 && report.bufferType == 1);
    assert (report.flagsBeforeMask == 0x5U && report.flagsAfterMask == 0x5U);

    // Resume check is a no-op in Probe mode.
    unsigned resumeCalls = 0;
    assert (ufsWbResumeCheck (
      report,
      [&] (uint8_t, uint32_t *) { ++resumeCalls; return 0; },
      [&] (uint8_t, uint32_t *) { ++resumeCalls; return 0; },
      [&] (uint8_t) { ++resumeCalls; return 0; }));
    assert (resumeCalls == 0 && report.resumeChecks == 0);
  }

  // 6. Probe mode on unhealthy device still captures flagsBeforeMask and ends in Skipped with zero SET_FLAG.
  {
    auto desc = makeDeviceDesc (0x0410, 0x100, 1, 1, 256);
    unsigned setCalls = 0;
    UfsWbReport report;
    ufsWbConfigure (
      report, UfsWbMode::Probe,
      [&] (uint8_t *dst, uint32_t, uint32_t *len) { memcpy (dst, desc.data (), desc.size ()); *len = static_cast<uint32_t> (desc.size ()); return 0; },
      [&] (uint8_t idn, uint32_t *val) { *val = (idn == kUfsWbAttrLifeTimeEst) ? 0x0bU : 5U; return 0; },
      [&] (uint8_t idn, uint32_t *val) { *val = (idn == kUfsWbFlagEnable) ? 1U : 0U; return 0; },
      [&] (uint8_t) { ++setCalls; return 0; });
    assert (report.state == kUfsWbStateSkipped && setCalls == 0 && report.flagsBeforeMask == 0x1U);
  }

  // 7. Full enable flow (native-ufs-wb=1): ordering 0x0e -> 0x10 -> 0x0f, readback, and post-enable size re-read.
  {
    auto desc = makeDeviceDesc (0x0410, 0x100, 1, 1, 256);
    uint32_t flags[3] = { 0, 0, 0 };
    uint32_t current = 0;
    uint32_t life = 2;
    std::vector<uint8_t> setOrder;
    UfsWbReport report;
    ufsWbConfigure (
      report, UfsWbMode::Enable,
      [&] (uint8_t *dst, uint32_t cap, uint32_t *len) {
        assert (cap >= desc.size ());
        memcpy (dst, desc.data (), desc.size ());
        *len = static_cast<uint32_t> (desc.size ());
        return 0;
      },
      [&] (uint8_t idn, uint32_t *val) {
        if (idn == kUfsWbAttrLifeTimeEst) *val = life;
        else if (idn == kUfsWbAttrAvailableSize) *val = 10;
        else if (idn == kUfsWbAttrCurrentSize) *val = current;
        else assert (false);
        return 0;
      },
      [&] (uint8_t idn, uint32_t *val) {
        assert (ufsWbFlagAllowed (idn));
        *val = flags[idn - kUfsWbFlagEnable];
        return 0;
      },
      [&] (uint8_t idn) {
        assert (ufsWbFlagAllowed (idn));
        setOrder.push_back (idn);
        flags[idn - kUfsWbFlagEnable] = 1;
        if (idn == kUfsWbFlagEnable) current = 256;
        return 0;
      });
    assert (report.state == kUfsWbStateEnabled);
    assert (setOrder == (std::vector<uint8_t> { 0x0e, 0x10, 0x0f }));
    assert (report.flagsBeforeMask == 0 && report.flagsAfterMask == 7 && report.flagsSetCount == 3);
    assert (report.currentAllocUnits == 256 && report.preserveUserSpace == 1);

    // 8a. Resume fast path: all 3 flags still 1 -> zero SET_FLAG calls, resumeKept == 1.
    setOrder.clear ();
    assert (ufsWbResumeCheck (
      report,
      [&] (uint8_t, uint32_t *) { assert (false && "fast path must not query attrs"); return 0; },
      [&] (uint8_t idn, uint32_t *val) { *val = flags[idn - kUfsWbFlagEnable]; return 0; },
      [&] (uint8_t idn) { setOrder.push_back (idn); return 0; }));
    assert (setOrder.empty () && report.resumeChecks == 1 && report.resumeKept == 1 && report.resumeRestores == 0);
    assert (report.resumeLastMaskBefore == 7 && report.resumeLastMaskAfter == 7);

    // 8b. Resume after deep sleep / host reset cleared volatile flags -> restores in 0x0e -> 0x10 -> 0x0f order.
    flags[0] = flags[1] = flags[2] = 0;
    current = 0;
    assert (ufsWbResumeCheck (
      report,
      [&] (uint8_t idn, uint32_t *val) {
        if (idn == kUfsWbAttrLifeTimeEst) *val = life;
        else if (idn == kUfsWbAttrAvailableSize) *val = 9;
        else if (idn == kUfsWbAttrCurrentSize) *val = current;
        return 0;
      },
      [&] (uint8_t idn, uint32_t *val) { *val = flags[idn - kUfsWbFlagEnable]; return 0; },
      [&] (uint8_t idn) {
        assert (ufsWbFlagAllowed (idn));
        setOrder.push_back (idn);
        flags[idn - kUfsWbFlagEnable] = 1;
        if (idn == kUfsWbFlagEnable) current = 256;
        return 0;
      }));
    assert (setOrder == (std::vector<uint8_t> { 0x0e, 0x10, 0x0f }));
    assert (report.resumeChecks == 2 && report.resumeKept == 1 && report.resumeRestores == 1 && report.resumeErrors == 0);
    assert (report.resumeLastMaskBefore == 0 && report.resumeLastMaskAfter == 7 && report.currentAllocUnits == 256);

    // 8c. Transient failure must not publish last wake's flags. Retry at the next wake.
    assert (!ufsWbResumeCheck (
      report,
      [&] (uint8_t, uint32_t *) { return 0; },
      [&] (uint8_t, uint32_t *) { return 0x2c2; },
      [&] (uint8_t) { return 0; }));
    assert (report.resumeChecks == 3 && report.resumeErrors == 1 && report.state == kUfsWbStateUnverified);
    assert (ufsWbCanRecheck (report) && !report.flagsAfterMask && report.flagsSetCount == 6);

    // 8d. Resume when device has reached EOL (life == 0x0b) and flags dropped -> refuses SET_FLAG, transitions to Skipped.
    flags[0] = flags[1] = flags[2] = 0;
    life = 0x0b;
    setOrder.clear ();
    assert (!ufsWbResumeCheck (
      report,
      [&] (uint8_t idn, uint32_t *val) {
        if (idn == kUfsWbAttrLifeTimeEst) *val = life;
        else if (idn == kUfsWbAttrAvailableSize) *val = 0;
        else if (idn == kUfsWbAttrCurrentSize) *val = 0;
        return 0;
      },
      [&] (uint8_t idn, uint32_t *val) { *val = flags[idn - kUfsWbFlagEnable]; return 0; },
      [&] (uint8_t idn) { setOrder.push_back (idn); return 0; }));
    assert (setOrder.empty () && report.state == kUfsWbStateSkipped);
  }

  // 9. Already-enabled flags preserved without redundant SET_FLAG calls.
  {
    auto desc = makeDeviceDesc (0x0310, 0x100, 1, 1, 128);
    uint32_t flags[3] = { 1, 0, 1 };
    std::vector<uint8_t> setOrder;
    UfsWbReport report;
    ufsWbConfigure (
      report, UfsWbMode::Enable,
      [&] (uint8_t *dst, uint32_t, uint32_t *len) { memcpy (dst, desc.data (), desc.size ()); *len = static_cast<uint32_t> (desc.size ()); return 0; },
      [&] (uint8_t idn, uint32_t *val) { *val = (idn == kUfsWbAttrCurrentSize) ? 128 : 3; return 0; },
      [&] (uint8_t idn, uint32_t *val) { *val = flags[idn - kUfsWbFlagEnable]; return 0; },
      [&] (uint8_t idn) { setOrder.push_back (idn); flags[idn - kUfsWbFlagEnable] = 1; return 0; });
    assert (report.state == kUfsWbStateEnabled);
    assert (setOrder == (std::vector<uint8_t> { 0x0f }));
    assert (report.flagsBeforeMask == 0x5 && report.flagsAfterMask == 0x7 && report.flagsSetCount == 1);
  }

  // 10. Unhealthy lifetime (0x0b) in Enable mode skips immediately without setting any flag.
  {
    auto desc = makeDeviceDesc (0x0400, 0x100, 1, 1, 256);
    unsigned sets = 0;
    UfsWbReport report;
    ufsWbConfigure (
      report, UfsWbMode::Enable,
      [&] (uint8_t *dst, uint32_t, uint32_t *len) { memcpy (dst, desc.data (), desc.size ()); *len = static_cast<uint32_t> (desc.size ()); return 0; },
      [&] (uint8_t idn, uint32_t *val) { *val = (idn == kUfsWbAttrLifeTimeEst) ? 0x0b : 5; return 0; },
      [&] (uint8_t, uint32_t *val) { *val = 0; return 0; },
      [&] (uint8_t) { ++sets; return 0; });
    assert (report.state == kUfsWbStateSkipped && sets == 0);
  }

  // 11. Flag readback mismatch reports error cleanly.
  {
    auto desc = makeDeviceDesc (0x0400, 0x100, 1, 1, 256);
    UfsWbReport report;
    ufsWbConfigure (
      report, UfsWbMode::Enable,
      [&] (uint8_t *dst, uint32_t, uint32_t *len) { memcpy (dst, desc.data (), desc.size ()); *len = static_cast<uint32_t> (desc.size ()); return 0; },
      [&] (uint8_t idn, uint32_t *val) { *val = (idn == kUfsWbAttrCurrentSize) ? 256 : 2; return 0; },
      [&] (uint8_t, uint32_t *val) { *val = 0; return 0; },
      [&] (uint8_t) { return 0; });
    assert (report.state == kUfsWbStateError && report.flagsSetCount == 1);
  }

  // 12. Serialized single-flight resume coordinator (Finding #1):
  //     - Nested recovery while busy sets pending=1 without mutating report concurrently and causes one bounded re-pass.
  //     - Recovery arriving after busy==0 gets false (must schedule its own async pooled check).
  //     - Persistent re-triggering caps cleanly at 2 passes (zero infinite loop).
  {
    UfsWbResumeSync sync;
    UfsWbReport shared;
    shared.mode = static_cast<uint32_t> (UfsWbMode::Enable);
    shared.state = kUfsWbStateEnabled;
    shared.sharedAllocUnits = 512;
    shared.currentAllocUnits = 512;
    shared.flagsAfterMask = 0x7U;

    uint32_t flags[3] = { 0, 0, 0 };
    uint32_t current = 0;
    unsigned commits = 0;
    bool simulatedNestedReset = false;

    assert (!ufsWbNotifyIfResumeBusy (sync));  // idle -> returns false (caller dispatches async)

    UfsWbReport snap;
    const bool ran = ufsWbRunSerializedResume (
      sync,
      [&] () { return shared; },
      [&] (const UfsWbReport &next) { shared = next; ++commits; },
      [&] (uint8_t idn, uint32_t *val) {
        if (idn == kUfsWbAttrLifeTimeEst) *val = 2;
        else if (idn == kUfsWbAttrAvailableSize) *val = 10;
        else if (idn == kUfsWbAttrCurrentSize) *val = current;
        return 0;
      },
      [&] (uint8_t idn, uint32_t *val) {
        *val = flags[idn - kUfsWbFlagEnable];
        return 0;
      },
      [&] (uint8_t idn) {
        // Simulate a host reset firing mid-pass 0 on the final flag (0x0f), wiping earlier 0x0e/0x10 flags!
        if (idn == kUfsWbFlagFlush && !simulatedNestedReset) {
          simulatedNestedReset = true;
          flags[0] = 0;
          flags[2] = 0;
          current = 0;
          // Nested recovery must detect busy==1, set pending, and NOT concurrently run ufsWbResumeCheck.
          assert (ufsWbNotifyIfResumeBusy (sync));
          // Re-entrant call while busy must immediately decline and leave pending set.
          assert (!ufsWbRunSerializedResume (
            sync, [&] () { return shared; }, [&] (const UfsWbReport &) { assert (false); },
            [&] (uint8_t, uint32_t *) { assert (false); return 0; },
            [&] (uint8_t, uint32_t *) { assert (false); return 0; },
            [&] (uint8_t) { assert (false); return 0; }));
        }
        flags[idn - kUfsWbFlagEnable] = 1;
        if (idn == kUfsWbFlagEnable) current = 512;
        return 0;
      },
      &snap);
    assert (ran && simulatedNestedReset);
    assert (sync.state == UfsWbResumeSync::Idle);
    // Pass 0 saw current=0 on post-set re-read (error) and pending==1 triggered Pass 1, which restored 0x0e & 0x10!
    assert (commits == 2 && shared.resumeChecks == 2 && shared.resumeRestores == 1 && shared.resumeErrors == 1);
    assert (flags[0] == 1 && flags[1] == 1 && flags[2] == 1 && shared.flagsAfterMask == 0x7U && shared.currentAllocUnits == 512);
    assert (snap.flagsAfterMask == 0x7U);

    // Bounded 2-pass cap: even if every pass re-triggers pending, coordinator stops after exactly 2 passes.
    unsigned passCount = 0;
    const bool ranBounded = ufsWbRunSerializedResume (
      sync,
      [&] () { return shared; },
      [&] (const UfsWbReport &next) { shared = next; },
      [&] (uint8_t, uint32_t *val) { *val = 1; return 0; },
      [&] (uint8_t idn, uint32_t *val) {
        if (idn == kUfsWbFlagEnable) {
          ++passCount;
          assert (ufsWbNotifyIfResumeBusy (sync));
        }
        *val = 1;
        return 0;
      },
      [&] (uint8_t) { return 0; });
    assert (ranBounded && passCount == 2 && sync.state == UfsWbResumeSync::Idle);
    // A reset on the final pass invalidates the observations, even if each
    // of the three flag reads appeared to succeed.
    assert (shared.state != kUfsWbStateEnabled && shared.flagsAfterMask == 0);
    unsigned health = 0;
    auto recheck = [&] () {
      return ufsWbResumeCheck (shared,
        [&] (uint8_t idn, uint32_t *v) {
          ++health;
          *v = idn == kUfsWbAttrCurrentSize ? current : 1;
          return 0;
        },
        [] (uint8_t, uint32_t *v) { *v = 1; return 0; },
        [] (uint8_t) { assert (false); return 0; });
    };
    // A full flag mask must not hide a failed capacity verification.
    current = 0;
    assert (!recheck () && health == 3 && shared.state != kUfsWbStateEnabled);
    current = 512;
    assert (recheck () && health == 6 && shared.state == kUfsWbStateEnabled);
    assert (shared.currentAllocUnits == 512 && shared.flagsAfterMask == 7);
  }
}

// Inject one completed host reset after every possible request or publication
// of the first pass. The new device state reports full flags but no buffer.
// No further SET may be based on the pre-reset reads.
void testResetBoundaries ()
{
  unsigned cases = 0;
  for (unsigned initial = 0; initial <= 7; ++initial) {
    const unsigned requests = initial == 7 ? 3 : 7 + 2 * (3 - __builtin_popcount (initial));
    for (unsigned boundary = 1; boundary <= requests + 1; ++boundary) {
      UfsWbResumeSync sync;
      UfsWbReport shared;
      shared.mode = static_cast<uint32_t> (UfsWbMode::Enable);
      shared.state = kUfsWbStateEnabled;
      shared.sharedAllocUnits = shared.currentAllocUnits = 512;
      shared.flagsAfterMask = 7;
      unsigned mask = initial, event = 0, staleSets = 0, freshAttrs = 0;
      bool reset = false;
      auto step = [&] () {
        if (++event != boundary) return;
        reset = true;
        mask = 7;
        assert (ufsWbNotifyIfResumeBusy (sync));
      };
      assert (ufsWbRunSerializedResume (
        sync, [&] () { return shared; },
        [&] (const UfsWbReport &r) { shared = r; step (); },
        [&] (uint8_t id, uint32_t *v) {
          if (reset) ++freshAttrs;
          *v = id == kUfsWbAttrCurrentSize ? (reset ? 0 : 512) : 1;
          step ();
          return 0;
        },
        [&] (uint8_t id, uint32_t *v) {
          *v = (mask >> (id - kUfsWbFlagEnable)) & 1;
          step ();
          return 0;
        },
        [&] (uint8_t id) {
          if (reset) ++staleSets;
          mask |= 1U << (id - kUfsWbFlagEnable);
          step ();
          return 0;
        }));
      assert (reset && shared.resumeChecks == 2);
      assert (!staleSets && freshAttrs >= 3);
      assert (shared.state == kUfsWbStateUnverified && !shared.currentAllocUnits);
      assert (!ufsWbNotifyIfResumeBusy (sync));
      ++cases;
    }
  }
  std::printf ("PASS %u UFS reset boundaries over all eight initial flag masks\n", cases);
}

// A reset racing the first publication is either handled by the owner or
// returned to the caller for deferred work. The resetter never owns the report.
void testConcurrentReset ()
{
  UfsWbResumeSync sync;
  std::atomic<unsigned> sequence{0}, done{0};
  constexpr unsigned cycles = 20000;
  unsigned pending = 0;
  bool handled = false;
  std::thread resetter ([&] {
    for (unsigned i = 1; i <= cycles; ++i) {
      while (sequence.load (std::memory_order_acquire) != i) std::this_thread::yield ();
      if (i % 3 == 2) std::this_thread::yield ();
      handled = ufsWbNotifyIfResumeBusy (sync);
      done.store (i, std::memory_order_release);
    }
  });
  for (unsigned i = 1; i <= cycles; ++i) {
    UfsWbReport r;
    r.mode = static_cast<uint32_t> (UfsWbMode::Enable);
    r.state = kUfsWbStateEnabled;
    r.currentAllocUnits = r.sharedAllocUnits = 128;
    r.flagsAfterMask = 7;
    bool published = false;
    assert (ufsWbRunSerializedResume (sync, [&] { return r; },
      [&] (const UfsWbReport &next) {
        r = next;
        if (published) return;
        published = true;
        sequence.store (i, std::memory_order_release);
        if (i % 3 == 0) std::this_thread::yield ();
      },
      [] (uint8_t id, uint32_t *v) { *v = id == kUfsWbAttrCurrentSize ? 0 : 1; return 0; },
      [] (uint8_t, uint32_t *v) { *v = 1; return 0; },
      [] (uint8_t) { assert (false); return 1; }));
    while (done.load (std::memory_order_acquire) != i) std::this_thread::yield ();
    assert (sync.state == UfsWbResumeSync::Idle);
    if (handled) {
      assert (r.resumeChecks == 2 && r.state == kUfsWbStateUnverified && !r.currentAllocUnits);
      ++pending;
    } else {
      assert (r.resumeChecks == 1 && r.state == kUfsWbStateEnabled);
    }
  }
  resetter.join ();
  std::printf ("PASS %u UFS notifications racing commit (%u in flight, %u deferred)\n",
               cycles, pending, cycles - pending);
}

// ---- RootCommands.h READ_DESCRIPTOR & SET_FLAG UPIU framing / response parsing tests ----
namespace rc_test {

#include "RootTransportLayout.h"

using IOReturn = int;
using IOLock = int;
constexpr IOReturn kIOReturnSuccess = 0;
constexpr IOReturn kIOReturnBadArgument = 1;
constexpr IOReturn kIOReturnNotReady = 2;
constexpr IOReturn kIOReturnNotWritable = 3;
constexpr IOReturn kIOReturnIOError = 4;
constexpr IOReturn kIOReturnTimeout = 5;
constexpr IOReturn kIOReturnBusy = 6;
constexpr IOReturn kIOReturnError = 7;
constexpr IOReturn kIOReturnUnsupported = 8;
constexpr unsigned kMicrosecondScale = 1;
constexpr int THREAD_UNINT = 0;

struct FakeHost {
  uintptr_t hc = 1;
  uint8_t *virt = nullptr;
  uint64_t phys = 0x880000000ULL;
  bool ready = true;
  bool down = false;
  IOLock *lock = nullptr;
} gHost;

UfsRootDiagnostics gRootDiagnostic;
uint32_t gHcIs = 0;
uint32_t gHcDb = 0;
uint64_t gNowTick = 1000;
uint64_t gDmaLimit = 1ULL << 36;

enum class SimMode {
  ValidDesc89,
  ValidDesc98Padded100,
  WrongOpcodeEcho,
  WrongTag,
  QueryFailStatus,
  EmptySegLen,
  OverrunSegLen,
  TsfEchoesReqLen255,
  ValidFlagRead1,
  ValidFlagSet,
  FullDeviceE2E,
};
SimMode gSimMode = SimMode::ValidDesc89;
bool gSimIrqMode = false;
unsigned gSimAsyncSubmits = 0;
std::vector<uint8_t> gSimDesc;
uint32_t gSimLife = 2;
uint32_t gSimAvail = 10;
uint32_t gSimCurrent = 0;
uint32_t gSimFlags[3] = { 0, 0, 0 };
std::vector<uint8_t> gSimSetLog;
uint8_t gLastReqUcd[32] = {};
uint32_t gLastUtrd0 = 0;
uint32_t gLastUtrd6 = 0;
uint32_t gLastUtrd7 = 0;

void ufsDmaWmb () {}
void ufsDmaRmb () {}
uint32_t read32 (uintptr_t, unsigned off)
{
  if (off == 0x20) return gHcIs;
  if (off == 0x58) return gHcDb;
  return 0;
}
IOReturn recordTransport (IOReturn r, uint32_t ocs)
{
  gRootDiagnostic.result = static_cast<uint32_t> (r);
  gRootDiagnostic.ocs = ocs;
  return r;
}
uint64_t mach_absolute_time () { return gNowTick; }
uint64_t hostMicros (uint64_t ticks) { return ticks; }
void clock_interval_to_deadline (uint32_t val, unsigned, uint64_t *dl) { *dl = gNowTick + val; }
void IODelay (unsigned) { ++gNowTick; }
void IOSleep (unsigned) { ++gNowTick; }
void IOLockLock (IOLock *) {}
void IOLockUnlock (IOLock *) {}
void IOLockSleep (IOLock *, void *, int) {}
void IOLockWakeup (IOLock *, void *, bool) {}

struct UfsSlot;
bool hostInterruptMode () { return gSimIrqMode; }
bool hostAsyncDown () { return false; }
bool hostAsyncRecovering () { return false; }
bool hostRecoverOwner () { return false; }
bool hostRecoverFault (const char *) { return false; }
void hostRequeueLater (unsigned) {}
void hostCpuQosBegin () {}
void hostCpuQosEnd () {}
void hostAccountStoreOp (bool, uint64_t) {}
uint32_t hostFatalStatusMask () { return ufsFatalStatusMask (false, false); }
uint64_t hostDmaAddress (const void *) { return 0; }
bool hostAsyncSubmit (const UfsSlot &, uint64_t, UfsAsyncCallback, void *) { return false; }
bool hostAsyncSubmitDirect (const UfsSlot &slot, uint64_t);
void hostAsyncWaitDirect (unsigned, int *status, uint32_t *ocs, bool *live)
{
  *status = kUfsAsyncOk;
  *ocs = 0;
  *live = false;
}
void hostWrite (unsigned off, uint32_t v);

static void hostWbKickLocked ();
#include "RootCommands.h"

unsigned storeMode () { return 0; }

static void simulateSlotQuery (const UfsSlot &slot)
{
  memcpy (gLastReqUcd, slot.ucd, sizeof (gLastReqUcd));
  const uint32_t *utrd = reinterpret_cast<const uint32_t *> (slot.utrd);
  gLastUtrd0 = utrd[0];
  gLastUtrd6 = utrd[6];
  gLastUtrd7 = utrd[7];
  reinterpret_cast<uint32_t *> (slot.utrd)[2] = 0;  // OCS = SUCCESS

  uint8_t *rsp = slot.ucd + kRspOffset;
  memset (rsp, 0, 512);
  rsp[0] = 0x36;              // QUERY RESPONSE
  rsp[2] = 0x00;              // LUN
  rsp[3] = slot.ucd[3];       // Tag echo
  rsp[5] = slot.ucd[5];       // Query function echo
  rsp[6] = 0x00;              // Query response = SUCCESS
  rsp[12] = slot.ucd[12];     // Opcode echo
  rsp[13] = slot.ucd[13];     // IDN echo
  rsp[14] = slot.ucd[14];     // Index echo
  rsp[15] = slot.ucd[15];     // Selector echo

  switch (gSimMode) {
    case SimMode::ValidDesc89: {
      const uint16_t n = static_cast<uint16_t> (gSimDesc.size ());
      rsp[10] = static_cast<uint8_t> (n >> 8);
      rsp[11] = static_cast<uint8_t> (n);
      rsp[18] = static_cast<uint8_t> (n >> 8);
      rsp[19] = static_cast<uint8_t> (n);
      memcpy (rsp + 32, gSimDesc.data (), n);
      break;
    }
    case SimMode::ValidDesc98Padded100: {
      const uint16_t actual = static_cast<uint16_t> (gSimDesc.size ());
      const uint16_t padded = static_cast<uint16_t> ((actual + 3U) & ~3U);
      rsp[10] = static_cast<uint8_t> (padded >> 8);
      rsp[11] = static_cast<uint8_t> (padded);
      rsp[18] = static_cast<uint8_t> (actual >> 8);
      rsp[19] = static_cast<uint8_t> (actual);
      memcpy (rsp + 32, gSimDesc.data (), actual);
      break;
    }
    case SimMode::WrongOpcodeEcho:
      rsp[12] = 0x03;
      rsp[11] = 0x59;
      break;
    case SimMode::WrongTag:
      rsp[3] = static_cast<uint8_t> (slot.ucd[3] ^ 0x55);
      rsp[11] = 0x59;
      break;
    case SimMode::QueryFailStatus:
      rsp[6] = 0xf8;  // Invalid IDN
      break;
    case SimMode::EmptySegLen:
      rsp[10] = 0;
      rsp[11] = 0;
      break;
    case SimMode::OverrunSegLen:
      rsp[10] = 0;
      rsp[11] = 200;  // exceeds caller cap=128
      rsp[18] = 0;
      rsp[19] = 200;
      break;
    case SimMode::TsfEchoesReqLen255: {
      // Real UFS 4.x interop (Finding #3): device echoes reqLen=255 in rsp[18..19] while
      // Data Segment Length (rsp[10..11]) holds the actual 89-byte descriptor size.
      const uint16_t n = static_cast<uint16_t> (gSimDesc.size ());
      rsp[10] = static_cast<uint8_t> (n >> 8);
      rsp[11] = static_cast<uint8_t> (n);
      rsp[18] = 0x00;
      rsp[19] = 0xff;
      memcpy (rsp + 32, gSimDesc.data (), n);
      break;
    }
    case SimMode::ValidFlagRead1:
      rsp[23] = 1;
      break;
    case SimMode::ValidFlagSet:
      rsp[23] = 1;
      break;
    case SimMode::FullDeviceE2E: {
      const uint8_t op = slot.ucd[12];
      const uint8_t idn = slot.ucd[13];
      if (op == 0x01 && idn == 0x00) {
        const uint16_t n = static_cast<uint16_t> (gSimDesc.size ());
        rsp[10] = static_cast<uint8_t> (n >> 8);
        rsp[11] = static_cast<uint8_t> (n);
        rsp[18] = static_cast<uint8_t> (n >> 8);
        rsp[19] = static_cast<uint8_t> (n);
        memcpy (rsp + 32, gSimDesc.data (), n);
      } else if (op == 0x03) {
        uint32_t val = 0;
        if (idn == kUfsWbAttrLifeTimeEst) val = gSimLife;
        else if (idn == kUfsWbAttrAvailableSize) val = gSimAvail;
        else if (idn == kUfsWbAttrCurrentSize) val = gSimCurrent;
        else { rsp[6] = 0xf8; break; }
        putBe32 (rsp + 20, val);
      } else if (op == 0x05) {
        if (idn < kUfsWbFlagEnable || idn > kUfsWbFlagFlushHibernate) { rsp[6] = 0xf8; break; }
        rsp[23] = static_cast<uint8_t> (gSimFlags[idn - kUfsWbFlagEnable]);
      } else if (op == 0x06) {
        if (idn < kUfsWbFlagEnable || idn > kUfsWbFlagFlushHibernate) { rsp[6] = 0xf8; break; }
        gSimSetLog.push_back (idn);
        gSimFlags[idn - kUfsWbFlagEnable] = 1;
        if (idn == kUfsWbFlagEnable) gSimCurrent = 1024;
        rsp[23] = 1;
      } else {
        rsp[6] = 0xf6;
      }
      break;
    }
  }
}

static void (*afterQuery) ();
bool hostAsyncSubmitDirect (const UfsSlot &slot, uint64_t)
{
  ++gSimAsyncSubmits;
  simulateSlotQuery (slot);
  if (afterQuery) afterQuery ();
  return true;
}

void hostWrite (unsigned off, uint32_t v)
{
  if (off == 0x20) { gHcIs &= ~v; return; }
  if (off != 0x58) return;
  for (unsigned s = 0; s < 4; ++s) {
    const UfsSlot slot = ufsSlot (s);
    if (!(v & slot.bit)) continue;
    simulateSlotQuery (slot);
    gHcDb &= ~slot.bit;
  }
}

alignas (4096) uint8_t gUtrdBuf[4096];
alignas (4096) uint8_t gUcdBuf[4 * kUcdStride];
alignas (4096) uint8_t gDataBuf[4 * kDataMax];

void setupTransport ()
{
  gHcIs = 0;
  gHcDb = 0;
  gHost.ready = true;
  gHost.down = false;
  memset (gUtrdBuf, 0, sizeof (gUtrdBuf));
  memset (gUcdBuf, 0, sizeof (gUcdBuf));
  memset (gDataBuf, 0, sizeof (gDataBuf));
  for (unsigned s = 0; s < 4; ++s) {
    hostSlotGeometry (s, gUtrdBuf + 32 * s, s, gUcdBuf + s * kUcdStride, 0x881000000ULL + s * kUcdStride,
                      gDataBuf + s * kDataMax, 0x882000000ULL + s * kDataMax);
  }
  hostSlotsInit (4, nullptr);
}

void testQueryReadDescAndWbFlagFraming ()
{
  setupTransport ();

  // 1. Valid 89-byte UFS 4.1 Device Descriptor read on slot 2 (checks slot.entry tag, big-endian reqLen, UTRD direction=0).
  gSimDesc = makeDeviceDesc (0x0410, 0x100, 1, 1, 768, 0x59);
  gSimMode = SimMode::ValidDesc89;
  uint8_t out[255] = {};
  uint32_t outLen = 0;
  assert (hostQueryReadDescOn (ufsSlot (2), 0x00, 0x00, out, sizeof (out), &outLen) == kIOReturnSuccess);
  assert (outLen == 0x59 && memcmp (out, gSimDesc.data (), 0x59) == 0);
  // Verify Query Request UPIU framing bytes.
  assert (gLastReqUcd[0] == 0x16);                  // QUERY REQUEST
  assert (gLastReqUcd[3] == 2);                     // Task Tag == slot.entry
  assert (gLastReqUcd[5] == 0x01);                  // Standard Read Request
  assert (gLastReqUcd[12] == 0x01);                 // READ DESCRIPTOR
  assert (gLastReqUcd[13] == 0x00 && gLastReqUcd[14] == 0x00 && gLastReqUcd[15] == 0x00);
  assert (gLastReqUcd[18] == 0x00 && gLastReqUcd[19] == 0xff);  // reqLen = 255 BE
  assert (((gLastUtrd0 >> 25) & 3U) == 0U);         // UTRD direction = 0 (no PRDT DMA)
  assert ((gLastUtrd6 & 0xffffU) == (512U >> 2));   // Response UPIU length = 512B
  assert ((gLastUtrd7 & 0xffffU) == 0U);            // PRDT entries = 0

  UfsWbDescriptorInfo info;
  assert (ufsWbParseDeviceDesc (out, outLen, &info));
  assert (info.specVersion == 0x0410 && info.sharedAllocUnits == 768 && ufsWbDescriptorEligible (info));

  // 2. Extended 98-byte descriptor with 4-byte padded Data Segment Length (100B) parses exact 98 bytes via TSF length.
  gSimDesc = makeDeviceDesc (0x0410, 0x100, 1, 1, 1024, 98);
  gSimMode = SimMode::ValidDesc98Padded100;
  assert (hostQueryReadDesc (0x00, 0x00, out, sizeof (out), &outLen) == kIOReturnSuccess);
  assert (outLen == 98 && memcmp (out, gSimDesc.data (), 98) == 0);
  assert (ufsWbParseDeviceDesc (out, outLen, &info) && info.sharedAllocUnits == 1024);

  // 2b. Real UFS 4.x interop (Finding #3): device echoes reqLen=255 in TSF rsp[18..19] while
  // Data Segment Length (rsp[10..11]) holds actual 89-byte descriptor -> MUST clamp to segLen and succeed.
  gSimDesc = makeDeviceDesc (0x0410, 0x100, 1, 1, 896, 0x59);
  gSimMode = SimMode::TsfEchoesReqLen255;
  memset (out, 0, sizeof (out));
  outLen = 0;
  assert (hostQueryReadDesc (0x00, 0x00, out, sizeof (out), &outLen) == kIOReturnSuccess);
  assert (outLen == 0x59 && memcmp (out, gSimDesc.data (), 0x59) == 0);
  assert (ufsWbParseDeviceDesc (out, outLen, &info) && info.sharedAllocUnits == 896 && ufsWbDescriptorEligible (info));

  // 3. Invalid arguments rejected before touching slot.
  assert (hostQueryReadDesc (0x00, 0x00, nullptr, 255, &outLen) == kIOReturnBadArgument);
  assert (hostQueryReadDesc (0x00, 0x00, out, 0, &outLen) == kIOReturnBadArgument);
  assert (hostQueryReadDesc (0x00, 0x00, out, 481, &outLen) == kIOReturnBadArgument);
  assert (hostQueryReadDesc (0x00, 0x00, out, 255, nullptr) == kIOReturnBadArgument);

  // 4. Protocol errors & negative responses are rejected cleanly without poisoning gHost.down.
  gSimMode = SimMode::WrongOpcodeEcho;
  assert (hostQueryReadDesc (0x00, 0x00, out, 255, &outLen) == kIOReturnIOError && gRootDiagnostic.protocol == 5 && !gHost.down);
  gSimMode = SimMode::WrongTag;
  assert (hostQueryReadDesc (0x00, 0x00, out, 255, &outLen) == kIOReturnIOError && gRootDiagnostic.protocol == 2 && !gHost.down);
  gSimMode = SimMode::QueryFailStatus;
  assert (hostQueryReadDesc (0x00, 0x00, out, 255, &outLen) == kIOReturnError && !gHost.down);
  gSimMode = SimMode::EmptySegLen;
  assert (hostQueryReadDesc (0x00, 0x00, out, 255, &outLen) == kIOReturnIOError && gRootDiagnostic.protocol == 6 && !gHost.down);
  gSimMode = SimMode::OverrunSegLen;
  assert (hostQueryReadDesc (0x00, 0x00, out, 128, &outLen) == kIOReturnIOError && gRootDiagnostic.protocol == 6 && !gHost.down);

#if NATIVE_UFS_DATA_WRITES
  // 5. hostQuerySetWbFlagOn strictly enforces runtime whitelist {0x0e, 0x0f, 0x10} and never permits WRITE_DESCRIPTOR (0x02).
  gSimMode = SimMode::ValidFlagSet;
  for (unsigned idn = 0; idn < 256; ++idn) {
    const IOReturn r = hostQuerySetWbFlagOn (ufsSlot (0), static_cast<uint8_t> (idn));
    if (idn == 0x0e || idn == 0x0f || idn == 0x10) {
      assert (r == kIOReturnSuccess);
      assert (gLastReqUcd[0] == 0x16 && gLastReqUcd[5] == 0x81 && gLastReqUcd[12] == 0x06 && gLastReqUcd[13] == idn);
    } else {
      assert (r == kIOReturnBadArgument);
    }
  }
  uint32_t dummy = 0;
  // The host itself still needs SET FLAG fDeviceInit (UfsReset.h).
  assert (hostQueryOn (ufsSlot (0), 6, 1, &dummy) == kIOReturnSuccess);
  for (unsigned id = 0; id < 256; ++id) {
    if (id == 1 || id == 0x0e || id == 0x0f || id == 0x10) continue;
    assert (hostQueryOn (ufsSlot (0), 6, static_cast<uint8_t> (id), &dummy) == kIOReturnBadArgument);
  }
  assert (hostQueryOn (ufsSlot (0), 0x02, 0x00, &dummy) == kIOReturnBadArgument);  // WRITE_DESCRIPTOR forbidden
  assert (hostQueryOn (ufsSlot (0), 0x04, 0x00, &dummy) == kIOReturnBadArgument);  // WRITE_ATTRIBUTE forbidden
  assert (hostQueryOn (ufsSlot (0), 0x07, 0x0e, &dummy) == kIOReturnBadArgument);  // CLEAR_FLAG forbidden
  assert (hostQueryOn (ufsSlot (0), 0x08, 0x0e, &dummy) == kIOReturnBadArgument);  // TOGGLE_FLAG forbidden

  // 6. End-to-end integration: ufsWbConfigure (Probe & Enable) + ufsWbResumeCheck over real RootCommands.h UPIUs.
  {
    gSimDesc = makeDeviceDesc (0x0410, 0x100, 1, 1, 1024, 0x59);
    gSimMode = SimMode::FullDeviceE2E;
    gSimLife = 1;
    gSimAvail = 10;
    gSimCurrent = 0;
    gSimFlags[0] = gSimFlags[1] = gSimFlags[2] = 0;
    gSimSetLog.clear ();

    const UfsSlot slot = ufsSlot (0);
    UfsWbReport probeRep;
    ufsWbConfigure (
      probeRep, UfsWbMode::Probe,
      [&] (uint8_t *dst, uint32_t cap, uint32_t *len) -> int { return hostQueryReadDescOn (slot, 0x00, 0x00, dst, cap, len); },
      [&] (uint8_t idn, uint32_t *val) -> int { return hostQueryOn (slot, 0x03, idn, val); },
      [&] (uint8_t idn, uint32_t *val) -> int { return hostQueryOn (slot, 0x05, idn, val); },
      [&] (uint8_t idn) -> int { return hostQuerySetWbFlagOn (slot, idn); });
    assert (probeRep.state == kUfsWbStateProbed && gSimSetLog.empty ());
    assert (probeRep.specVersion == 0x0410 && probeRep.sharedAllocUnits == 1024 && probeRep.currentAllocUnits == 0);
    assert (probeRep.flagsBeforeMask == 0 && probeRep.flagsAfterMask == 0);

    UfsWbReport enRep;
    ufsWbConfigure (
      enRep, UfsWbMode::Enable,
      [&] (uint8_t *dst, uint32_t cap, uint32_t *len) -> int { return hostQueryReadDescOn (slot, 0x00, 0x00, dst, cap, len); },
      [&] (uint8_t idn, uint32_t *val) -> int { return hostQueryOn (slot, 0x03, idn, val); },
      [&] (uint8_t idn, uint32_t *val) -> int { return hostQueryOn (slot, 0x05, idn, val); },
      [&] (uint8_t idn) -> int { return hostQuerySetWbFlagOn (slot, idn); });
    assert (enRep.state == kUfsWbStateEnabled);
    assert (gSimSetLog == (std::vector<uint8_t> { 0x0e, 0x10, 0x0f }));
    assert (enRep.currentAllocUnits == 1024 && enRep.flagsBeforeMask == 0 && enRep.flagsAfterMask == 7 && enRep.flagsSetCount == 3);

    // Simulate post-recovery async pooled-slot WB restore in interrupt mode (Finding #2):
    // uses hostSlotTake()/hostSlotGive() + interrupt-mode direct wait, leaving gPolledOutstanding == 0 throughout!
    gSimIrqMode = true;
    gSimAsyncSubmits = 0;
    gSimFlags[0] = gSimFlags[1] = gSimFlags[2] = 0;
    gSimCurrent = 0;
    gSimSetLog.clear ();
    bool pooled = false;
    const UfsSlot recSlot = hostSlotTake (&pooled);
    assert (pooled && gPolledOutstanding == 0);
    assert (ufsWbResumeCheck (
      enRep,
      [&] (uint8_t idn, uint32_t *val) -> int { return hostQueryOn (recSlot, 0x03, idn, val); },
      [&] (uint8_t idn, uint32_t *val) -> int { return hostQueryOn (recSlot, 0x05, idn, val); },
      [&] (uint8_t idn) -> int { return hostQuerySetWbFlagOn (recSlot, idn); }));
    hostSlotGive (recSlot, pooled);
    assert (gSimAsyncSubmits > 0 && gPolledOutstanding == 0 && gSlotPool.isIdle ());
    assert (gSimSetLog == (std::vector<uint8_t> { 0x0e, 0x10, 0x0f }));
    assert (enRep.resumeChecks == 1 && enRep.resumeRestores == 1 && enRep.resumeErrors == 0 && enRep.currentAllocUnits == 1024);
    gSimIrqMode = false;
  }

#endif
  // Reference unused RootCommands.h static functions so -Werror stays clean.
  (void) gDmaLimit;
  (void) &storeMode;
  (void) &hostNop;
  (void) &hostScsi;
  (void) &hostQueryRead;
  (void) &hostSyncCache;
  (void) &hostStoreAsyncRetry;
  (void) &hostStoreSubmitAsync;
  (void) &hostUnmap4k;
#if NATIVE_UFS_DATA_WRITES
  (void) &hostScsiReadShort;
#endif
  (void) &hostRead4k;
  (void) &hostWrite4k;
  (void) &hostPrepareRequeue;
  (void) &hostRecoverySlot;
  (void) &hostSlotGeometryRegionA;
  (void) &hostSlotTryTakeBatch;
}

#include "worker.inc"
}  // namespace rc_test

// ---- RootPower.h + WriteBooster.h resume re-check & P-NEG-4 non-fatal queue release test ----
namespace rp_wb_test {
using IOReturn = int;
using IOLock = int;
constexpr IOReturn kIOReturnSuccess = 0;

struct FakeHc {
  uint32_t cap = 1U << 23;
  uint32_t ahit = 0;
  uint32_t is = 0;
  uint32_t ie = 0;
  uint32_t db = 0;
  uint32_t tmdb = 0;
  uint32_t hce = 1, utrlba = 0x1000, utrlbau = 0, utrlrsr = 1;
  uint32_t ucmdarg3 = 0;
  uint32_t read32 (unsigned off) const {
    switch (off) {
      case 0x00: return cap;
      case 0x18: return ahit;
      case 0x20: return is;
      case 0x24: return ie;
      case 0x30: return 0x10fU;
      case 0x34: return hce;
      case 0x50: return utrlba;
      case 0x54: return utrlbau;
      case 0x58: return db;
      case 0x60: return utrlrsr;
      case 0x78: return tmdb;
      case 0x9c: return ucmdarg3;
      default: return 0;
    }
  }
  void write32 (unsigned off, uint32_t v) {
    if (off == 0x18) ahit = v;
    else if (off == 0x20) is &= ~v;
    else if (off == 0x24) ie = v;
  }
} gHc;

struct FakeHost { uintptr_t hc = 1; bool ready = true; bool down = false; IOLock *lock = nullptr; } gHost;
IOLock *gSlotLock = nullptr;
bool gHostHeld = false;
uint64_t gHoldWaits = 0;
UfsSlotPool gSlotPool;
void *gSlotWaitHead = nullptr;
uint64_t gStoreRegionBlocks = 0;
uint32_t gTxLane = 0;
unsigned gPanics = 0;

UfsWbReport gWb;
uint32_t gWbFlags[3] = { 1, 1, 1 };
uint32_t gWbCurrent = 512;
bool gWbFailQueries = false;
bool gResumeSawHeld = false;

uint32_t read32 (uintptr_t, unsigned off) { return gHc.read32 (off); }
void hostWrite (unsigned off, uint32_t v) { gHc.write32 (off, v); }
void hostPowerLog (const char *, ...) {}
void hostPowerPanic (const char *) { ++gPanics; }
void IOLockLock (IOLock *) {}
void IOLockUnlock (IOLock *) {}
void IOLockWakeup (IOLock *, void *, bool) {}
void IOSleep (unsigned) {}
uint64_t mach_absolute_time () { return 100; }
uint64_t hostMicros (uint64_t t) { return t; }
uint32_t hostOutstandingMask () { return 0; }
bool hostAsyncDown () { return false; }
bool hostAsyncRecovering () { return false; }
bool hostRecoverRun (const char *) { return true; }
bool hostRecoverFault (const char *) { return true; }
unsigned storeMode () { return 0; }
int ufsSlot (unsigned i) { return static_cast<int> (i); }
IOReturn hostSyncOn (int) { return kIOReturnSuccess; }
IOReturn hostNop () { return kIOReturnSuccess; }
void hostCpuQosQuiesce () {}
void hostCpuQosResume () {}
void hostAsyncDisarmTimeout () {}
bool hostPowerGateClocks (const char **, uint32_t *g) { *g = 9; return true; }
bool hostPowerRestoreClocks (const char **) { return true; }
bool hostPowerClocksUp () { return true; }
uint32_t hostFatalStatusMask () { return ufsFatalStatusMask (false, false); }
void hostAutoHibern8Notify (bool) {}
bool hostLinkCommand (uint32_t cmd, uint32_t arg, const char **) {
  if (cmd == 0x01 && arg == 0x00410000U) { gHc.ucmdarg3 = gTxLane; return true; }
  if (cmd == 0x17) { gTxLane = 1; return true; }
  if (cmd == 0x18) { gTxLane = 0; return true; }
  return false;
}
void hostWbKickLocked () {}
void hostPowerResumeWriteBooster () {
  gResumeSawHeld = gHostHeld;
  (void) ufsWbResumeCheck (
    gWb,
    [] (uint8_t idn, uint32_t *v) -> int {
      if (gWbFailQueries) return 7;
      if (idn == kUfsWbAttrLifeTimeEst) *v = 2;
      else if (idn == kUfsWbAttrAvailableSize) *v = 10;
      else if (idn == kUfsWbAttrCurrentSize) *v = gWbCurrent;
      return 0;
    },
    [] (uint8_t idn, uint32_t *v) -> int {
      if (gWbFailQueries) return 7;
      *v = gWbFlags[idn - kUfsWbFlagEnable];
      return 0;
    },
    [] (uint8_t idn) -> int {
      if (gWbFailQueries) return 7;
      gWbFlags[idn - kUfsWbFlagEnable] = 1;
      if (idn == kUfsWbFlagEnable) gWbCurrent = 512;
      return 0;
    });
}

#include "UfsReset.h"
#include "RootPower.h"

void testHibern8ResumeRestoresWbAndNeverHangsApfs ()
{
  gSlotPool.init (32);
  gWb = {};
  gWb.mode = static_cast<uint32_t> (UfsWbMode::Enable);
  gWb.state = kUfsWbStateEnabled;
  gWb.sharedAllocUnits = 512;
  gWb.currentAllocUnits = 512;
  gWb.flagsAfterMask = 0x7U;

  // Cycle 1: deep sleep wipes volatile WB flags -> hostResume restores them while queue held, then releases queue.
  assert (hostSuspend ());
  assert (gHostHeld && gPower.state == UfsPower::Suspended);
  gWbFlags[0] = gWbFlags[1] = gWbFlags[2] = 0;
  gWbCurrent = 0;
  gResumeSawHeld = false;
  assert (hostResume ());
  assert (gResumeSawHeld && !gHostHeld && gPower.state == UfsPower::On && gPanics == 0);
  assert (gWb.resumeChecks == 1 && gWb.resumeRestores == 1 && gWb.resumeErrors == 0 && gWb.flagsAfterMask == 0x7U);

  // Cycle 2: WB query fails during resume -> P-NEG-4 guarantee: hostResume STILL succeeds and releases gHostHeld!
  assert (hostSuspend ());
  assert (gHostHeld);
  gWbFailQueries = true;
  assert (hostResume ());
  assert (!gHostHeld && gPower.state == UfsPower::On && gPanics == 0);
  assert (gWb.resumeChecks == 2 && gWb.resumeErrors == 1);

  (void) &hostAutoHibernateStart;
}
}  // namespace rp_wb_test

}  // namespace

int main ()
{
  testWriteBoosterStateMachine ();
  testResetBoundaries ();
  testConcurrentReset ();
  rc_test::testQueryReadDescAndWbFlagFraming ();
  rc_test::testWorker ();
  rp_wb_test::testHibern8ResumeRestoresWbAndNeverHangsApfs ();
  std::printf ("ufs-write-booster: ALL PASS\n");
  return 0;
}
