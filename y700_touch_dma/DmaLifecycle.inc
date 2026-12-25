// SPDX-License-Identifier: BSD-2-Clause-Patent
// Included in ErhaiTouchHID. All hardware transitions run on its existing
// serialized path, before worker startup or after worker shutdown.
void publishDma() {
    setProperty("TouchSpiMode", geniDmaActive ? "geni-se4-dma" : "bitbang-fallback");
    setProperty("TouchSpiClockHz", uint64_t(geniDmaActive ? geniClockHz : 0), 32);
    setProperty("TouchDmaXfers", dmaXferCount, 64);
    setProperty("TouchDmaFails", uint64_t(dmaFailCount), 32);
    setProperty("TouchDmaWakeRebinds", uint64_t(dmaWakeRebinds), 32);
    setProperty("TouchDmaPinned", dmaSmmuPinRetained);
}
// Retaining a mapping does not imply that the serial engine has stopped.
// Never issue another reset after a timeout (including during release).
bool dmaStopFailed = false;
bool parkDma() {
    if (dmaStopFailed) return false;
    if (!dmaSeClocked) return true;
    if (!geniDmaQuiesceSe()) {
        dmaSmmuPinRetained = true;
        dmaStopFailed = true;
        return false;
    }
    dmaSeClocked = false;
    return true;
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
    if (!dmaMapMmio() || !dmaInstallSmmu() || !geniDmaConfigureClockAndProbe(true)) {
        fallbackToBitbang("startup");
        return;
    }
    configureGeniDmaPins();
    geniDmaActive = true;
    publishDma();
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
