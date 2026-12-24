// SPDX-License-Identifier: LicenseRef-MITNC-1.0
// Only the copy thread submits frames. The mode setter waits for idle.
// If CTL1 was programmed both slots stay read-only until a poll succeeds.
bool NativeGopDisplay::extFlipPresent(y700frame::Present r)
{
    if (!externalDoubleActive() || !fExtFlipSymbol || !fExtBufs[fExtBack] ||
        fExtBack == fExtFront || r.poll != fExtPending.poll) return false;
    IOService *dp = ensureExtDp();
    if (!dp) return false;
    const uint32_t phys = fExtPhys[fExtBack];
    const auto result = dp->callPlatformFunction(fExtFlipSymbol, false,
        reinterpret_cast<void *>(uintptr_t(phys)), &r,
        reinterpret_cast<void *>(uintptr_t(fCatalog.generation)),
        reinterpret_cast<void *>(uintptr_t(fDpAppliedTiming)));
    r.source = {}; // a pending latch must never retain producer pointers
    if (r.decoderFault) setProperty("ext-ubwc-fault", 1ULL, 32);
    if (result != kIOReturnSuccess) {
        if (r.queued) {
            r.poll = true;
            fExtPending = r;
        }
        setProperty("ext-flip-failures", ++fExtFlipFails, 64);
        return false;
    }
    fExtPending = {};
    fExtTiled = r.tiled;
    fExtFront = fExtBack;
    fExtBack ^= 1;
    fScanout = fScanoutTarget = fExtBufs[fExtFront];
    fExtLatchUsSum += r.latchUs;
    if (r.latchUs > fExtLatchUsMax) fExtLatchUsMax = r.latchUs;
    setProperty("ext-flips", ++fExtFlips, 64);
    setProperty("ext-front", uint64_t(fExtFront), 32);
    setProperty("ext-ubwc-active", uint64_t(fExtTiled), 32);
    setProperty("ext-latch-us-max", uint64_t(fExtLatchUsMax), 32);
    return !r.decoderFault || r.poll;
}

bool NativeGopDisplay::extCompressed(IOSurface *base, IOSurface *cursor, const gopcompose::Overlay &o, Rect clip)
{
    const auto image = y700Image(base);
    auto *memory = ioSurfaceMemory(base);
    if (!externalDoubleActive() || fExtPending.poll || fExtFront > 1 || fExtBack != (fExtFront ^ 1) ||
        !fExtBufs[fExtBack] || !memory || !y700frame::backing(image, memory->getLength()) ||
        image.width != fVideo.v_width || image.height != fVideo.v_height) return false;
    y700frame::Present request{image.width, image.height, true};
    bool cached = false;
    const uint8_t *src = surfaceBytes(base, memory, &cached);
    if (!src) return false;
    src += image.offset;
    if (cached) invalidateForRead(src, image.bytes);
    // Opening one more surface must not evict the just-used base mapping.
    static_assert(kSurfaceMaps >= 2);
    request.source.base = src;
    request.source.bytes = image.bytes;
    if (cursor && o.visible && !clip.empty()) {
        auto &c = request.cursor;
        c = {uint32_t(clip.x), uint32_t(clip.y), uint32_t(clip.w), uint32_t(clip.h)};
        gopcompose::RowSource glyph{};
        Mapped map{};
        if (!c.valid(image.width,image.height) || !openSource(cursor, &glyph, &map, false) ||
            glyph.format != gopcompose::kFormatBGRA) return false;
        const int64_t x = int64_t(clip.x)-o.x, y = int64_t(clip.y)-o.y;
        if (x < 0 || y < 0 || x+c.width > glyph.width || y+c.height > glyph.height) return false;
        if (map.cached) {
            invalidateRows(glyph,x,x+c.width,y,y+c.height);
            __asm__ volatile("dsb sy" ::: "memory");
        }
        request.source.glyph = glyph.bytes + uint64_t(y)*glyph.rowBytes + uint64_t(x)*4;
        request.source.glyphStride = glyph.rowBytes;
        request.source.glyphBytes = (c.height-1)*glyph.rowBytes + c.width*4;
    }
    return extFlipPresent(request);
}
