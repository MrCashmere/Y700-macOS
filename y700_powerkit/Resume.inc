// SPDX-License-Identifier: BSD-2-Clause-Patent
// Adapted from drivers/soc/display/Sm8750Dpu/DpuSlices.cpp.
void sleepScanoutPostResume()
{
  if (!gSleepSvc) return;
  gSleepExternalActive = false;
  if (gSleepOn && gSleepState.stopped) {
    bool rebuilt = false;
    const bool powered = !y7Cycle.unsafe && coldWake(gSleepState.seq, &rebuilt);
    auto *intf = gSleepIntf ? reinterpret_cast<volatile uint32_t *>(gSleepIntf->getVirtualAddress()) : nullptr;
    sleep_scanout::Outcome out{};
    if (powered && intf) {
      const auto rd = [intf](uint32_t o) -> uint32_t { return intf[o >> 2]; };
      const auto wr = [intf](uint32_t o, uint32_t v) { intf[o >> 2] = v; __asm__ volatile("dsb sy" ::: "memory"); };
      out = sleep_scanout::start(rd, wr, [](uint32_t us) { IODelay(us); }, gSleepState);
      note("sleep scanout: resume %s (wrote=%#x st=%#x/%#x f=%u/%u)", out.why, out.wroteMask, out.after.st[0],
           out.after.st[1], out.after.f[0], out.after.f[1]);
    }
    // The GDSC can lose its registers even when its down acknowledgement
    // times out. Undo rebuilt the domain before the cancelled sleep returned.
    bool confirmed = powered && out.ok;
    if (confirmed && (rebuilt || y7Cycle.undoIrqs)) {
      confirmed = out.wroteMask == 3 && gColdSnap && cold::interruptsOn(gColdIo, *gColdSnap);
      if (!confirmed) note("Y700 DPU: interrupt restore unconfirmed");
    }
    const bool running = y7Cycle.finish(powered, rebuilt, confirmed, out.wroteMask);
    y7Cycle.undoIrqs = false;
    if (!running) {
      gColdDepth = 0;
      gColdFailed = true;
      note("Y700 DPU: resume unconfirmed, flips remain paused");
    }
    // Consume this entry even on failure. A duplicate wake must never
    // start an unpowered controller or unlock a failed scanout.
    gSleepState.stopped = false;
    gSleepState.stoppedMask = 0;
    flipPanelEnd(!running);
    y7Cycle.pause(!running);
  }
  // A blocked flip queue does not prove that both engines have stopped.
  // Keep the GPU scanout vote when restoring either link was inconclusive.
  gSleepScanoutStopped = false;
  publishScanout(gSleepSvc);
  gSleepSvc->setProperty("Y700ColdRebuilds", y7Cycle.rebuilds, 32);
  gSleepSvc->setProperty("Y700ColdCancelled", y7Cycle.cancellations, 32);
  gSleepSvc->setProperty("Y700ColdCancelRefused", y7Cycle.refused, 32);
  gSleepSvc->setProperty("Y700ScanoutBlocked", y7Cycle.paused() ? kOSBooleanTrue : kOSBooleanFalse);
  gSleepSvc->setProperty("Y700ColdFailed", gColdFailed ? kOSBooleanTrue : kOSBooleanFalse);
  publishY700Ready(gSleepSvc);
  if (!y7Cycle.unsafe) sleepProbeEnqueue(&gWakePending);
}
