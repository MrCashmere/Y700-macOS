// SPDX-License-Identifier: LicenseRef-MITNC-1.0
// Runs only on the copy thread with both surfaces retained by the job.
bool NativeGopDisplay::waitFrame(const Job &job, uint32_t &fence)
{
    const auto now = mach_absolute_time();
    uint64_t margin = 0;
    nanoseconds_to_absolutetime(500000, &margin);
    const auto period = effectivePeriodAbs();
    const auto due = goprefresh::fenceDeadlineAbs(now, __atomic_load_n(&fVsyncAbs, __ATOMIC_ACQUIRE),
                                                 period, margin);
    GpuFrame frame = {{job.base, job.overlay}, job.refresh ? now : UINT64_MAX, due, period, 0, 0};
    IOReturn status = kIOReturnNotReady;
    bool ok = y700frame::ready(frame, [&](const void *raw) {
        const auto image = y700Image(static_cast<const IOSurface *>(raw));
        if (image.layout == y700frame::Layout::linear) return true;
        if (!image.tiled() || raw != job.base || raw == job.overlay) return false;
#ifdef Y700_TURNIP_PANEL
        return fFlipMode && image.width == 1904 && image.height == 3040;
#else
        return externalDoubleActive() && image.width == fVideo.v_width && image.height == fVideo.v_height &&
               image.bytes <= erhaidpext::kCursorOffset;
#endif
    }, [&](GpuFrame &request) {
        IOService *gpu = ensureGpu();
        if (!gpu || !fGpuFrameSymbol) return false;
        status = gpu->callPlatformFunction(fGpuFrameSymbol, false, &request, nullptr, nullptr, nullptr);
        return status == kIOReturnSuccess;
    });
    fence = frame.fence;
    if (frame.done > now) {
        uint64_t elapsed = 0;
        absolutetime_to_nanoseconds(mach_absolute_time() - now, &elapsed);
        ++fGpuWaits;
        fGpuWaitNs += elapsed;
        if (elapsed > fGpuWaitMaxNs) fGpuWaitMaxNs = elapsed;
    }
    fLastFence = ok ? gopfence::Outcome::Retired :
                 status == kIOReturnTimeout ? gopfence::Outcome::Timeout : gopfence::Outcome::NotReady;
    if (!ok) ++fGpuNotRetired;
    return ok;
}
