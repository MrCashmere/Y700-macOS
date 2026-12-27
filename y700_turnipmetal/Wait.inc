// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#ifdef Y700_TM03
// Origin: yzddmr6/onepluspad-2pro-macos 83c80ab8e9744316909870f40e8de4b69eb6038a
// NativeGopDisplay.cpp, Copyright (c) 2026 yzddmr6 and contributors.
// Copyright (c) 2026, the macOS-DroidVM contributors and Leo Zhang (BSD-2-Clause-Patent).
// One governor (A830Dcvs::noteFrame), two objects in the GOP kext.
// A file-local flag would let the copy workers report overlapping frames.
extern bool y700GpuFrameTimed __attribute__((visibility("hidden")));
#ifdef Y700_TURNIP_PANEL
bool y700GpuFrameTimed = false;
#endif
#endif

// Runs only on the copy thread with both surfaces retained by the job.
bool NativeGopDisplay::waitFrame(const Job &job, uint32_t &fence)
{
    const auto now = mach_absolute_time();
    uint64_t margin = 0;
    nanoseconds_to_absolutetime(500000, &margin);
    const auto period = effectivePeriodAbs();
    const auto due = goprefresh::fenceDeadlineAbs(now, __atomic_load_n(&fVsyncAbs, __ATOMIC_ACQUIRE),
                                                 period, margin);
#ifdef Y700_TM03
    uint64_t budget = 0;
    nanoseconds_to_absolutetime(2000000000ull, &budget); // legacy display hold limit
    const auto deadline = y700frame::displayDeadline(now, budget, job.refresh);
#else
    const auto deadline = job.refresh ? now : UINT64_MAX;
#endif
    GpuFrame frame = {{job.base, job.overlay}, deadline, due, period, 0, 0};
    IOReturn status = kIOReturnNotReady;
#if defined(Y700_TURNIP_PANEL) && defined(Y700_TM03)
    // Distinguish metadata a later GPU poll cannot fix from a busy producer.
    fPanelRejected = job.base || job.overlay;
#endif
    bool ok = y700frame::ready(frame, [&](const void *raw) {
        const auto image = y700Image(static_cast<const IOSurface *>(raw));
#if defined(Y700_TURNIP_PANEL) && defined(Y700_TM03)
        if (raw == job.base) {
            const auto *surface = static_cast<const IOSurface *>(raw);
            const auto w = uint32_t(ioSurfaceWidth(surface)), h = uint32_t(ioSurfaceHeight(surface));
            const auto g = gopscale::resolve(job.geometry, w, h, 1904, 3040);
            // Only an omitted rectangle may default to the whole frame. resolve()
            // also normalizes malformed ROIs, which must never become valid flips.
            if ((job.geometry.source != Rect{} && job.geometry.source != g.source) ||
                (job.geometry.destination != Rect{} && job.geometry.destination != g.destination)) return false;
            if (image.tiled() && (g.source != gopcompose::panelRect(w, h) ||
                                  g.destination != gopcompose::panelRect(1904, 3040))) return false;
        }
#endif
        if (image.layout == y700frame::Layout::linear) return true;
        if (!image.tiled() || raw != job.base || raw == job.overlay) return false;
#ifdef Y700_TURNIP_PANEL
        if (!fFlipMode) return false;
#ifdef Y700_TM03
        if (y700frame::panelUpscale(image.width, image.height, image.bytes)) {
            const auto *surface = static_cast<const IOSurface *>(raw);
            return ioSurfaceCompressionTypeOfPlane(surface, 0) == SurfaceCompressionAgx &&
                   ioSurfacePlaneBytesPerElement(surface, 0) == 4;
        }
#endif
        return image.width == 1904 && image.height == 3040;
#else
        return extFrameActive(image.width,image.height) && y700frame::backing(image,image.offset+image.bytes);
#endif
    }, [&](GpuFrame &request) {
#if defined(Y700_TURNIP_PANEL) && defined(Y700_TM03)
        fPanelRejected = false;
#endif
        IOService *gpu = ensureGpu();
        if (!gpu || !fGpuFrameSymbol) return false;
#ifdef Y700_TM03
        // Only serialize the hint. Both readers still need their own fence and deadline.
        const bool timed = request.wanted && !__atomic_exchange_n(&y700GpuFrameTimed, true, __ATOMIC_ACQUIRE);
        if (!timed) request.wanted = 0;
#endif
        status = gpu->callPlatformFunction(fGpuFrameSymbol, false, &request, nullptr, nullptr, nullptr);
#ifdef Y700_TM03
        if (timed) __atomic_store_n(&y700GpuFrameTimed, false, __ATOMIC_RELEASE);
#endif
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
