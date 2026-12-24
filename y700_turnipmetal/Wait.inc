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
    bool ok = y700frame::ready(frame, [](const void *raw) {
        const auto *s = static_cast<const IOSurface *>(raw);
        const uint32_t count = ioSurfacePlaneCount(s);
        if (!count) return ioSurfacePixelFormat(s) != gopcompose::kFormatBGRALossless;
        const auto type = ioSurfaceCompressionTypeOfPlane(s, 0);
        if (!type) return true;
        if (ioSurfacePixelFormat(s) != gopcompose::kFormatBGRALossless) return false;
        const auto bytes = ioSurfacePlaneBytesPerElement(s, 0);
        if (bytes != 4 || ioSurfacePlaneElementWidth(s, 0) != 1 || ioSurfacePlaneElementHeight(s, 0) != 1)
            return false;
        return y700frame::rows({ioSurfacePlaneOffset(s, 0), ioSurfacePlaneWidth(s, 0),
                                ioSurfacePlaneHeight(s, 0), ioSurfacePlaneBytesPerRow(s, 0),
                                4, 1, type, count, ioSurfaceAllocSize(s)});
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
