// SPDX-License-Identifier: BSD-2-Clause-Patent
// Run production recovery glue with the same simulated UPIUs as the command model.
using thread_call_param_t = void *;
using thread_call_t = void (*)(void *, void *);
constexpr int THREAD_CALL_PRIORITY_KERNEL = 0;
bool &gIrqMode = gSimIrqMode;
uint32_t bootMode;
thread_call_t queued;
struct NativeUfs {
  int refs = 0;
  unsigned snapshots = 0;
  void retain () { ++refs; }
  void release () { assert (refs == 1); --refs; }
  void setProperty (const char *key, const char *) {
    assert (refs == 1);
    if (!strcmp (key, "UfsWbSummary")) ++snapshots;
  }
  void setProperty (const char *, uint64_t, unsigned) { assert (refs == 1); }
};
bool PE_parse_boot_argn (const char *name, uint32_t *value, unsigned len) {
  assert (!strcmp (name, "native-ufs-wb") && len == sizeof bootMode);
  *value = bootMode;
  return true;
}
thread_call_t thread_call_allocate_with_priority (thread_call_t fn, void *, int) { return fn; }
void thread_call_enter (thread_call_t fn) { assert (fn && !queued); queued = fn; }
void thread_call_cancel_wait (thread_call_t fn) { if (queued == fn) queued = nullptr; }

#include "HostWriteBooster.inc"

void testWorker ()
{
  setupTransport ();
  gSimMode = SimMode::FullDeviceE2E;
  gSimDesc = makeDeviceDesc (0x0410, 0x100, 1, 1, 1024);
  gSimFlags[0] = gSimFlags[1] = gSimFlags[2] = 0;
  gSimSetLog.clear ();
  gSimAsyncSubmits = gSimCurrent = 0;
  gIrqMode = false;
  bootMode = 1;
  hostWbConfigure ();
  assert (gWbReport.state == kUfsWbStateDisabled);
  gIrqMode = true;
  for (auto arg : {0u, 3u, 0xffffffffu}) {
    bootMode = arg;
    hostWbConfigure ();
    assert (!gSimAsyncSubmits && gWbReport.state == kUfsWbStateDisabled);
  }
  NativeUfs service;
  bootMode = 2;
  hostWbConfigure ();
  hostWbStart (&service);
  hostWbAfterReset ();
  hostPowerResumeWriteBooster ();
  hostWbStop (&service);
  assert (!queued && gWbReport.state == kUfsWbStateProbed && gSimSetLog.empty ());
  assert (service.snapshots == 1 && !service.refs);

  bootMode = 1;
  hostWbConfigure ();
#if NATIVE_UFS_DATA_WRITES
  hostWbStart (&service);
  assert (gWbReport.state == kUfsWbStateEnabled && gSimSetLog.size () == 3);
  gSimSetLog.clear ();
  gSimFlags[1] = 0;
  unsigned slots[3];
  assert (hostSlotTryTakeBatch (3, slots));
  hostWbAfterReset ();
  assert (gWbDeferred && !queued);
  hostSlotGive (ufsSlot (slots[1]), true);
  assert (queued);
  auto run = [] () { auto fn = queued; queued = nullptr; assert (fn); fn (nullptr, nullptr); };
  // Another I/O can take the slot before the worker runs.
  bool pooled;
  auto busy = hostSlotTake (&pooled);
  run ();
  assert (!queued && gWbDeferred && !gWbQueued);
  hostSlotGive (busy, pooled);
  run ();
  assert (gLastReqUcd[3] == slots[1] && gSimSetLog == std::vector<uint8_t>{0x0f});
  assert (!queued && !gPolledOutstanding && gWbReport.resumeRestores == 1);
  hostSlotGive (ufsSlot (slots[0]), true);
  hostSlotGive (ufsSlot (slots[2]), true);
  assert (gSlotPool.isIdle ());
  // A deferred wake reset is covered by the synchronous check. An aborted
  // suspend instead releases its hold and schedules a worker.
  gHostHeld = true;
  hostWbAfterReset ();
  assert (gWbDeferred && !queued);
  hostPowerResumeWriteBooster ();
  gHostHeld = false;
  hostWbKickLocked ();
  assert (!queued && !gWbDeferred && gWbReport.resumeKept == 1);
  gHostHeld = true;
  hostWbAfterReset ();
  gHostHeld = false;
  hostWbKickLocked ();
  run ();
  assert (gWbReport.resumeKept == 2 && gSlotPool.isIdle ());
  hostWbAfterReset ();
  assert (queued);
  hostWbStop (&service);
  hostWbAfterReset ();
  assert (!queued && !gWbOwner && !service.refs && !gPolledOutstanding);

  // A successful reset between IRQ bring-up and IOService publication
  // clears a volatile flag. Start must arrange a recheck on a normal slot.
  hostWbConfigure ();
  gSimSetLog.clear ();
  gSimFlags[2] = 0;
  hostWbAfterReset ();
  assert (!queued);
  hostWbStart (&service);
  assert (queued);
  run ();
  assert (!queued && gSimSetLog == std::vector<uint8_t>{0x10});
  assert (gWbReport.flagsSetCount == 1 && gWbReport.resumeRestores == 1);
  // After a reset, a full mask alone cannot prove that the buffer survived.
  gSimCurrent = 0;
  hostWbAfterReset ();
  assert (queued && gWbReport.state == kUfsWbStateUnverified);
  run ();
  assert (gWbReport.state == kUfsWbStateUnverified && !gWbReport.currentAllocUnits);
  gSimCurrent = 1024;
  hostWbAfterReset ();
  run ();
  assert (gWbReport.state == kUfsWbStateEnabled && gWbReport.currentAllocUnits == 1024);
  assert (!queued && gSlotPool.isIdle () && gSimSetLog.size () == 1);
  hostWbStop (&service);

  // A startup reset can arrive between SETs, before the worker exists.
  // Stop the original sequence, then recheck the allocation and lifetime
  // on a normal slot after discovery rather than continuing with stale data.
  gSimSetLog.clear ();
  gSimFlags[0] = gSimFlags[1] = gSimFlags[2] = 0;
  gSimCurrent = 0;
  afterQuery = [] () {
    if (gSimSetLog.empty ()) return;
    afterQuery = nullptr;
    gSimLife = 11;
    hostWbAfterReset ();
  };
  hostWbConfigure ();
  assert (!afterQuery && !queued && gSimSetLog.size () == 1);
  hostWbStart (&service);
  assert (queued);
  run ();
  assert (gWbReport.state == kUfsWbStateSkipped && gWbReport.life == 11);
  assert (gSimSetLog.size () == 1 && !queued && gSlotPool.isIdle ());
  hostWbStop (&service);
#else
  assert (gWbReport.state == kUfsWbStateDisabled && gSimSetLog.empty ());
  for (uint8_t id : {0x0e, 0x0f, 0x10}) {
    uint32_t value = 0;
    assert (hostQuerySetWbFlagOn (ufsSlot (0), id) == kIOReturnBadArgument);
    assert (hostQueryOn (ufsSlot (0), 6, id, &value) == kIOReturnBadArgument);
  }
#endif
}
