// SPDX-License-Identifier: BSD-2-Clause-Patent
// Adapted from chenyuhao0628/legion-y700-gen4-macos @ 0c58a093b16317806a316ee00e1ce1d38c12a14b, 07-haptics-camera-ota-ufs.patch.
// The disk's slot lock protects snapshots and publication lifetime, never a query or an IORegistry update.
static UfsWbReport gWbReport;
static UfsWbResumeSync gWbSync;
static thread_call_t gWbRecoverCall;
static NativeUfs *gWbOwner;
static bool gWbStarting, gWbDeferred, gWbQueued;

static UfsWbReport hostWbSnapshot ()
{
  IOLockLock (gSlotLock);
  const auto copy = gWbReport;
  IOLockUnlock (gSlotLock);
  return copy;
}

static void hostWbCommit (const UfsWbReport &next)
{
  IOLockLock (gSlotLock);
  gWbReport = next;
  if (gWbSync.interrupted () && ufsWbCanRecheck (gWbReport)) ufsWbInvalidate (gWbReport);
  IOLockUnlock (gSlotLock);
}

static void hostWbPublish ()
{
  IOLockLock (gSlotLock);
  NativeUfs *svc = gWbOwner;
  if (svc) svc->retain ();
  const auto r = gWbReport;
  IOLockUnlock (gSlotLock);
  if (!svc) return;
  char summary[256];
  snprintf (summary, sizeof (summary),
            "mode=%u state=%s spec=0x%04x feat=0x%x type=%u preserve=%u shared=%u cur=%u "
            "life=%u avail=%u flags=0x%x->0x%x set=%u err=0x%x resume=%u/%u/%u/%u",
            r.mode, ufsWbStateName (r.state), r.specVersion, r.features, r.bufferType,
            r.preserveUserSpace, r.sharedAllocUnits, r.currentAllocUnits, r.life, r.available,
            r.flagsBeforeMask, r.flagsAfterMask, r.flagsSetCount, r.lastError,
            r.resumeChecks, r.resumeKept, r.resumeRestores, r.resumeErrors);
  svc->setProperty ("UfsWbSummary", summary);
  svc->setProperty ("UfsWbState", ufsWbStateName (r.state));
  svc->setProperty ("UfsWbMode", r.mode, 32);
  svc->setProperty ("UfsWbDescLength", r.descLength, 32);
  svc->setProperty ("UfsWbFlagsAfterMask", r.flagsAfterMask, 32);
  svc->setProperty ("UfsWbFlagsSetCount", r.flagsSetCount, 32);
  svc->setProperty ("UfsWbLastError", r.lastError, 32);
  svc->setProperty ("UfsWbResumeChecks", r.resumeChecks, 32);
  svc->setProperty ("UfsWbResumeKept", r.resumeKept, 32);
  svc->setProperty ("UfsWbResumeRestores", r.resumeRestores, 32);
  svc->setProperty ("UfsWbResumeErrors", r.resumeErrors, 32);
  svc->release ();
}

static void hostWbCheck (const UfsSlot &slot)
{
  if (!hostInterruptMode () || !gHost.ready || gHost.down || hostAsyncDown ()) return;
  ufsWbRunSerializedResume (
    gWbSync, hostWbSnapshot, hostWbCommit,
    [&slot] (uint8_t id, uint32_t *v) { return hostQueryOn (slot, 3, id, v); },
    [&slot] (uint8_t id, uint32_t *v) { return hostQueryOn (slot, 5, id, v); },
    [&slot] (uint8_t id) { return hostQuerySetWbFlagOn (slot, id); });
}

static void hostPowerResumeWriteBooster ()
{
  // RootPower holds an already drained queue. Publish only after releasing it.
  IOLockLock (gSlotLock);
  gWbDeferred = false;
  const bool active = gWbOwner && ufsWbCanRecheck (gWbReport);
  IOLockUnlock (gSlotLock);
  if (active) hostWbCheck (ufsSlot (0));
}

// Called with gSlotLock held. A held or saturated queue reconsiders deferred
// work when the hold is released or a slot becomes free. Never jump a waiter.
static void hostWbKickLocked ()
{
  if (gWbDeferred && !gWbQueued && gWbOwner && !gHostHeld && !gSlotWaitHead && gSlotPool.freeCount ()) {
    gWbQueued = true;
    thread_call_enter (gWbRecoverCall);
  }
}

static void hostWbWorker (thread_call_param_t, thread_call_param_t)
{
  IOLockLock (gSlotLock);
  const int index = gWbDeferred && gWbOwner && !gSlotWaitHead ? gSlotPool.tryAlloc (gHostHeld) : -1;
  if (index < 0) {
    gWbQueued = false;
    IOLockUnlock (gSlotLock);
    return;
  }
  gWbDeferred = false;
  IOLockUnlock (gSlotLock);
  const auto slot = ufsSlot (static_cast<unsigned> (index));
  hostWbCheck (slot);
  hostSlotGive (slot, true);
  hostWbPublish ();
  IOLockLock (gSlotLock);
  gWbQueued = false;
  hostWbKickLocked ();
  IOLockUnlock (gSlotLock);
}

static void hostWbAfterReset ()
{
  // A polled query on the recovery slot can leave gPolledOutstanding set on timeout.
  IOLockLock (gSlotLock);
  if (gWbStarting) {
    // Configuration and partition discovery run before IOService::start.
    // Do not allocate a slot until those users of slot zero have finished.
    gWbDeferred = true;
    if (ufsWbCanRecheck (gWbReport)) ufsWbInvalidate (gWbReport);
  } else if (gWbOwner && gWbRecoverCall && ufsWbCanRecheck (gWbReport)) {
    ufsWbInvalidate (gWbReport);
    if (!ufsWbNotifyIfResumeBusy (gWbSync)) {
      gWbDeferred = true;
      hostWbKickLocked ();
    }
  }
  IOLockUnlock (gSlotLock);
}

static void hostWbConfigure ()
{
  uint32_t arg = 0;
  if (!PE_parse_boot_argn ("native-ufs-wb", &arg, sizeof (arg)) || arg > 2 || !gIrqMode ||
      (arg == 1 && !NATIVE_UFS_DATA_WRITES)) arg = 0;
  if (arg == 1 && !gWbRecoverCall) {
    gWbRecoverCall = thread_call_allocate_with_priority (hostWbWorker, nullptr, THREAD_CALL_PRIORITY_KERNEL);
    if (!gWbRecoverCall) arg = 0;
  }
  IOLockLock (gSlotLock);
  gWbStarting = arg == 1;
  gWbDeferred = false;
  IOLockUnlock (gSlotLock);
  UfsWbReport r;
  bool interruptedSet = false;
  ufsWbConfigure (
    r, static_cast<UfsWbMode> (arg),
    [] (uint8_t *dst, uint32_t cap, uint32_t *n) { return hostQueryReadDesc (0, 0, dst, cap, n); },
    [] (uint8_t id, uint32_t *v) { return hostQueryRead (3, id, v); },
    [] (uint8_t id, uint32_t *v) { return hostQueryRead (5, id, v); },
    [&] (uint8_t id) -> int {
      IOLockLock (gSlotLock);
      interruptedSet = gWbDeferred;
      IOLockUnlock (gSlotLock);
      return interruptedSet ? kUfsWbAborted : hostQuerySetWbFlagOn (ufsSlot (0), id);
    });
  IOLockLock (gSlotLock);
  // Reaching SET proves that descriptor and initial health checks passed.
  // Never grant retry eligibility to an unqualified or unreadable device.
  if (gWbDeferred && r.state == kUfsWbStateError && (interruptedSet || r.flagsSetCount)) ufsWbInvalidate (r);
  if (!ufsWbCanRecheck (r)) gWbStarting = gWbDeferred = false;
  else if (gWbDeferred) ufsWbInvalidate (r);
  gWbReport = r;
  IOLockUnlock (gSlotLock);
}

static void hostWbStart (NativeUfs *svc)
{
  IOLockLock (gSlotLock);
  gWbOwner = svc;
  gWbStarting = false;
  hostWbKickLocked ();
  IOLockUnlock (gSlotLock);
  hostWbPublish ();
}

static void hostWbStop (NativeUfs *svc)
{
  IOLockLock (gSlotLock);
  const bool owner = gWbOwner == svc;
  if (owner) {
    gWbOwner = nullptr;
    gWbDeferred = gWbQueued = false;
  }
  IOLockUnlock (gSlotLock);
  // The worker gives its slot back under the same lock. Stop it before
  // tearing down the timeout and CPU QoS paths used by interrupt-mode queries.
  if (owner && gWbRecoverCall) thread_call_cancel_wait (gWbRecoverCall);
}
