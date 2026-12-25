// SPDX-License-Identifier: BSD-2-Clause-Patent
// Included in ErhaiTouchHID. All hardware transitions run on its existing
// serialized path, before worker startup or after worker shutdown.
#ifdef Y700_TOUCH_DMA_BURST
static constexpr unsigned kFirmwareBurst = 4096;
// The GPIO writer retries a single failing command. Never do that for a
// burst: only loadController() may retry from the controller reset.
bool writeFirmwareBurst(uint32_t address, const uint8_t *data, unsigned remaining) {
    static_assert(kFirmwareBurst + 1 <= erhaitouch::dmasmmu::kDmaBufBytes);
    auto cancelled = [&] { return shouldSleep() || __atomic_load_n(&stopping, __ATOMIC_ACQUIRE); };
    while (remaining) {
        const unsigned room = kFirmwareBurst - address % kFirmwareBurst;
        const unsigned length = remaining < room ? remaining : room;
        const uint8_t page[] = {0xff, uint8_t(address >> 15), uint8_t(address >> 7)};
        const uint8_t header = uint8_t(0x80u | (address & 0x7fu));
        if (cancelled() || !geniDmaXfer(page, sizeof(page), nullptr, 0, nullptr, 0, 0) ||
            cancelled() || !geniDmaXfer(&header, 1, data, length, nullptr, 0, 0))
            return false;
        address += length;
        data += length;
        remaining -= length;
    }
    return !cancelled();
}
#endif
void publishDma() {
    setProperty("TouchSpiMode", geniDmaActive ? "geni-se4-dma" : "bitbang-fallback");
    setProperty("TouchSpiClockHz", uint64_t(geniDmaActive ? geniClockHz : 0), 32);
    setProperty("TouchDmaXfers", dmaXferCount, 64);
    setProperty("TouchDmaFails", uint64_t(dmaFailCount), 32);
    setProperty("TouchDmaWakeRebinds", uint64_t(dmaWakeRebinds), 32);
    setProperty("TouchDmaPinned", dmaSmmuPinRetained);
#ifdef Y700_TOUCH_DMA_BURST
    setProperty("Y700TouchDmaBurstBytes", uint64_t(geniDmaActive ? kFirmwareBurst : 0), 32);
#endif
}
// Retaining a mapping does not imply that the serial engine has stopped.
// Never issue another reset after a timeout (including during release).
bool dmaStopFailed = false;
bool finishDmaStop(bool confirmed) {
    if (geniSe) mmioWr(geniSe, erhaitouch::genispi::kSeIrqEn, 0u);
    if (!confirmed) {
        dmaSmmuPinRetained = true;
        dmaStopFailed = true;
        return false;
    }
    dmaSeClocked = false;
    return true;
}
bool parkDma() {
    if (dmaStopFailed) return false;
    if (!dmaSeClocked) return true;
    return finishDmaStop(geniDmaQuiesceSe());
}
void stopDma() {
    geniDmaActive = false;
    if (!parkDma() || dmaSmmuPinRetained) return;
    if (dmaDetachSmmu()) dmaDropBackingIfSafe();
}
bool readTouchFrame(uint8_t *frame, unsigned length) {
    const bool wasDma = geniDmaActive;
    read(0x130900, frame, length);
    if (!wasDma || geniDmaActive) return true;
    // A GPIO retry can see the next frame or a valid-checksum zero frame.
    // Cancel before the wake machine reloads instead of synthesizing a tap.
    releasePen();
    cancelAllTouches();
    return false;
}
void fallbackToBitbang(const char *why) {
    stopDma();
    configureBitbangPins();
    publishDma();
    IOLog("ErhaiTouch: SE4 -> GPIO (%s), retained=%u\n", why, unsigned(dmaSmmuPinRetained));
}
void startDma() {
#ifdef Y700_TOUCH_GPIO_CONTROL
    // Preserve the audited boot command and cold-resume policy for A/B.
    setProperty("Y700TouchGpioControl", true);
    publishDma();
#else
    if (dmaStopFailed || !dmaMapMmio() || !dmaInstallSmmu() || !geniDmaConfigureClockAndProbe(true)) {
        fallbackToBitbang("startup");
        return;
    }
    configureGeniDmaPins();
    geniDmaActive = true;
    publishDma();
#endif
}
bool loadController(IOBufferMemoryDescriptor *image) {
    auto *bytes = static_cast<const uint8_t *>(image->getBytesNoCopy());
    const bool startedWithDma = geniDmaActive;
    if (download(bytes)) {
        if (geniDmaActive) publishDma();
        return true;
    }
    if (!startedWithDma || shouldSleep() || __atomic_load_n(&stopping, __ATOMIC_ACQUIRE))
        return false;
    if (geniDmaActive) fallbackToBitbang("download");
    return download(bytes);
}
void releaseDma() {
    stopDma();
    OSSafeReleaseNULL(smmuMap);
    OSSafeReleaseNULL(geniSeMap);
    OSSafeReleaseNULL(geniQupMap);
    OSSafeReleaseNULL(geniGccMap);
    smmuVa = 0;
    geniSe = geniQup = geniGcc = nullptr;
}
