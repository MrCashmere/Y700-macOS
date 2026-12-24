// SPDX-License-Identifier: LicenseRef-MITNC-1.0
// CTL1 only. A timed out flush still owns its target until confirmed or
// until INTF0 has stopped. The copy worker must poll before touching either slot.
namespace ub = sm8750dpu::ubwc;
struct Scan {
    uint32_t pending = 0, flush = 0;
    bool tiled = false, cursor = false, disabled = false;
    bool nextTiled = false, nextCursor = false;
} gScan;

bool sharedLayout()
{
    // Shared by all displays. Only the panel driver sets these words.
    for (auto word : ub::kMdssWords)
        if (mdssRead(word.offset) != word.value) return false;
    return true;
}

bool cursorFree()
{
    for (unsigned i=0; i<6; ++i) {
        if (i == kCtlIdx) continue;
        const uint32_t b = kCtlBase + i*kCtlStride;
        if ((mmioRd(b+kCtlPipeActive) | mmioRd(b+kCtlFetchActive)) & 2u) return false;
    }
    return true;
}

void cursorStage(uint32_t addr, y700frame::Cursor c)
{
    // Straight alpha, like the panel's DMA4 cursor. The GOP has already
    // clipped the glyph into the back slot. Never touch LM5 or MERGE.
    const uint32_t stage = kLm4 + lmStage(1);
    if (c.width) {
        const uint32_t size = (c.height << 16) | c.width;
        programDma0(gTiming, kDma1);
        mmioWr(kDma1+kSrcFormat, 0x000237ffu);
        mmioWr(kDma1+kSrc0Addr, addr + uint32_t(erhaidpext::kCursorOffset));
        mmioWr(kDma1+kYStride0, erhaidpext::kCursorSide * 4);
        mmioWr(kDma1+kSrcSize, size);
        mmioWr(kDma1+kOutSize, size);
        mmioWr(kDma1+kSrcXy, 0);
        mmioWr(kDma1+kOutXy, (c.y << 16) | c.x);
        for (uint32_t ext : kPixExt) mmioWr(kDma1+ext+8, size);
    }
    mmioWr(stage+kLmConstAlpha, c.width ? 0x03ff0000u : 0);
    mmioWr(stage+kLmBlendOp, c.width ? 0x40000602u : 0);
    mmioWr(stage+kLmFgSrcSel, c.width ? 0xc001u : kNoSource);
    mmioWr(kCtl1+kCtlFetchActive, pipes(c.width != 0));
    mmioWr(kCtl1+kCtlPipeActive, pipes(c.width != 0));
}

// The service holds the mode lease and the scan lock. No producer bytes
// reach the framebuffer before generation, layout and slot validation.
bool copyPayload(uint32_t addr, const y700frame::Present &r, const y700frame::Image &image)
{
    const auto &src = r.source;
    const auto &c = r.cursor;
    const uint64_t row = uint64_t(c.width)*4;
    if (!src.base || src.bytes != image.bytes ||
        (c.width && (!src.glyph || src.glyphStride < row || src.glyphStride > UINT32_MAX ||
                     src.glyphBytes < (c.height-1)*src.glyphStride+row))) return false;
    auto *stores = frameStores();
    if (!stores) return false;
    auto *dst = stores + (addr-erhaidpext::kFramebufferPhys);
    memcpy(dst,src.base,size_t(image.bytes));
    for (unsigned y=0; y<c.height; ++y)
        memcpy(dst+erhaidpext::kCursorOffset+y*erhaidpext::kCursorSide*4,
               src.glyph+y*src.glyphStride,size_t(row));
    return true;
}

bool stageFrame(uint32_t addr, y700frame::Present &r)
{
    if (!runningLocked() || !gTiming.doubleFrame() || gTiming.dual || gTiming.packed() ||
        !gTiming.validFrame(addr) || addr == gFrontPhys ||
        gTiming.width != r.width || gTiming.height != r.height) return false;
    if (r.poll)
        return gScan.pending == addr && gScan.nextTiled == r.tiled;
    bool cursor = r.cursor.width != 0;
    if (gScan.pending || !r.cursor.valid(r.width,r.height) || (cursor && !r.tiled) ||
        (cursor && !cursorFree())) return false;
    const uint32_t flush = kDma0FlushBit |
        (cursor || gScan.cursor ? kCtlFlushCtl | kLm4FlushBit : 0u) |
        (cursor ? kDma1FlushBit : 0u);
    if (mmioRd(kCtl1+kCtlFlush) & flush) return false;
    if (gScan.tiled && (mmioRd(kDma0+kUbwcError) & ~ub::kErrorClear)) {
        gScan.disabled = true;
        mmioWr(kDma0+kUbwcError, ub::kErrorClear);
        note("UBWC error on DMA0, refusing compressed frames until modeset");
        r.decoderFault = true;
        if (r.tiled) {
            auto *stores = frameStores();
            if (!stores) return false;
            bzero(stores+(addr-erhaidpext::kFramebufferPhys),size_t(r.width)*r.height*4);
            r.cursor = {};
            r.tiled = cursor = false;
        }
    }
    const auto image = r.tiled ? y700frame::native(r.width,r.height) : y700frame::Image{};
    if (r.tiled && (gScan.disabled || !sharedLayout() ||
                    !y700frame::backing(image, erhaidpext::kCursorOffset))) {
        r.decoderFault = gScan.disabled;
        return false;
    }
    if (r.tiled && !copyPayload(addr,r,image)) return false;
    __asm__ volatile("dsb sy" ::: "memory");
    if (r.tiled) {
        if (!gScan.tiled) {
            for (auto w : ub::kPipeWords) mmioWr(kDma0+w.offset, w.value);
            mmioWr(kDma0+kSrcFormat, (kFormatBgra & ~ub::kFormatFrameMask) | ub::kFormatFrameUbwc);
            mmioWr(kDma0+kOpMode, kOpModePeOverride | ub::kOpModeDecompress);
        }
        mmioWr(kDma0+kSrc2Addr, addr);
        mmioWr(kDma0+kYStride1, image.flagsPitch);
        mmioWr(kDma0+kYStride0, image.pitch);
        mmioWr(kDma0+kUbwcError, ub::kErrorClear);
    } else if (gScan.tiled) {
        programDma0(gTiming, kDma0);
    }
    mmioWr(kDma0+kSrc0Addr, addr + uint32_t(image.flagsBytes));
    if (cursor || gScan.cursor) cursorStage(addr,r.cursor);
    gScan.pending = addr;
    gScan.nextTiled = r.tiled;
    gScan.nextCursor = cursor;
    gScan.flush = flush;
    mmioWr(kCtl1+kCtlFlush, flush);
    return true;
}

bool presentLocked(uint32_t addr, y700frame::Present &r)
{
    r.queued = r.decoderFault = false;
    if (!stageFrame(addr,r)) return false;
    const uint64_t began = mach_absolute_time();
    r.queued = true;
    for (unsigned i=0; i<2500; ++i) {
        const bool flushed = !(mmioRd(kCtl1+kCtlFlush) & gScan.flush);
        uint64_t ns = 0;
        absolutetime_to_nanoseconds(mach_absolute_time()-began, &ns);
        r.latchUs = uint32_t(ns/1000);
        if (flushed) {
            if (!runningLocked()) return false;
            gFrontPhys = addr;
            gScan.tiled = gScan.nextTiled;
            gScan.cursor = gScan.nextCursor;
            gScan.pending = 0;
            r.queued = false;
            return true;
        }
        if (r.poll || r.latchUs >= gTiming.waitLimitUs()) break;
        if (r.latchUs + 2000 < gTiming.waitLimitUs()) IOSleep(1);
        else IODelay(20);
    }
    return false;
}
