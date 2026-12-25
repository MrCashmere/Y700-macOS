// SPDX-License-Identifier: LicenseRef-MITNC-1.0
// Called by the VT encoder worker, outside s->lock. Teardown joins this
// worker and can wake a VPU wait, but cannot wake a GPU timeline.
static bool y700Encoding(EncHostSession *s) {
  IOLockLock(s->lock);
  const bool active = !s->stopping && !s->invalidating && !s->firstError;
  IOLockUnlock(s->lock);
  return active;
}

static bool y700WaitInput(EncHostSession *s, const OSObject *surface) {
  uint64_t now = 0, slice = 0, budget = 0;
  clock_get_uptime(&now);
  nanoseconds_to_absolutetime(20000000, &slice);
  nanoseconds_to_absolutetime(kHoldReplyMs * 1000000, &budget);
  if (!slice || !budget || budget >= UINT64_MAX - now) return false;
  const uint64_t end = now + budget;
  while (now < end && y700Encoding(s)) {
    const uint64_t until = end - now > slice ? now + slice : end;
    GpuFrame frame{{surface, nullptr}, until, 0, 0, 0, 0};
    const IOReturn status = sm8750_gpu_frame_wait(&frame);
    if (status == kIOReturnSuccess) return y700Encoding(s);
    if (status != kIOReturnTimeout) return false;
    clock_get_uptime(&now);
  }
  return false;
}
