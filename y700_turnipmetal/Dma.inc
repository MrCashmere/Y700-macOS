// SPDX-License-Identifier: LicenseRef-MITNC-1.0
// CTL1 only. A timed out flush still owns its target until confirmed or
// until INTF0 has stopped. The copy worker must poll before touching either slot.
namespace ub = sm8750dpu::ubwc;
struct Scan {
    uint32_t pending = 0, flush = 0;
    bool tiled = false, cursor = false, disabled = false;
    bool nextTiled = false, nextCursor = false;
    bool windows = false;
} gScan;

bool validFront() {
    if (gScan.tiled && y700window::supported(gTiming.width,gTiming.height))
        return gScan.windows && y700window::index(gFrontPhys) >= 0;
    return gTiming.validFrame(gFrontPhys);
}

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
        if ((mmioRd(b+kCtlPipeActive) | mmioRd(b+kCtlFetchActive)) & (gTiming.dual ? 4u : 2u)) return false;
    }
    return true;
}

constexpr auto dma2 = sm8750dpu::kPipes[6];
static_assert(dma2.id==2 && dma2.base==0x28000 && dma2.activeBit==2 && dma2.flushBit==24);

void cursorStage(uint32_t addr, y700frame::Cursor c)
{
    // Two source-split mixers use a single full-coordinate cursor, as on
    // the built-in panel. DMA1 belongs to the right image in that case.
    const bool dual = gTiming.dual;
    const uint32_t dma = dual ? dma2.base : kDma1;
    if (c.width) {
        const uint32_t size = (c.height << 16) | c.width;
        programDma0(gTiming,dma);
        mmioWr(dma+kSrcFormat, 0x000237ffu);
        mmioWr(dma+kUnpack,kUnpackBgra); // the 4K fallback would otherwise select RGB565
        mmioWr(dma+kSrc0Addr, addr);
        mmioWr(dma+kYStride0, erhaidpext::kCursorSide * 4);
        mmioWr(dma+kSrcSize, size);
        mmioWr(dma+kOutSize, size);
        mmioWr(dma+kSrcXy, 0);
        mmioWr(dma+kOutXy, (c.y << 16) | c.x);
        for (uint32_t ext : kPixExt) mmioWr(dma+ext+8, size);
    }
    for (unsigned i=0; i<(dual?2u:1u); ++i) {
        const uint32_t stage = (i?kLm5:kLm4)+lmStage(1);
        mmioWr(stage+kLmConstAlpha, c.width ? 0x03ff0000u : 0);
        mmioWr(stage+kLmBlendOp, c.width ? 0x40000602u : 0);
        mmioWr(stage+kLmFgSrcSel, c.width ? (dual ? 0xc002u : 0xc001u) : kNoSource);
    }
    const auto active = pipes(dual) | (c.width ? (dual ? 4u : 2u) : 0u);
    mmioWr(kCtl1+kCtlFetchActive, active);
    mmioWr(kCtl1+kCtlPipeActive, active);
}

// Only the scanout service chooses the back window. The synchronous
// transfer ends before the producer can reuse the IOSurface.
bool copyPayload(uint32_t addr, const y700frame::Present &r, const y700frame::Image &image)
{
    const auto &src = r.source;
    const auto &c = r.cursor;
    const uint64_t row = uint64_t(c.width)*4;
    if (!src.base || src.bytes != image.bytes ||
        (c.width && (!src.glyph || src.glyphStride < row || src.glyphStride > UINT32_MAX ||
                     src.glyphBytes < (c.height-1)*src.glyphStride+row))) return false;
    uint8_t *dst = nullptr;
    const int slot = y700window::index(addr);
    if (slot >= 0) {
        gScan.windows = true; // even a failed allocation may need deferred teardown
        dst = y700_dp_window_begin(r.width,r.height,unsigned(slot));
    } else if (gTiming.doubleFrame() && gTiming.validFrame(addr)) {
        auto *stores = frameStores();
        if (stores) dst = stores+(addr-erhaidpext::kFramebufferPhys);
    }
    if (!dst) return false;
    memcpy(dst,src.base,size_t(image.bytes));
    for (unsigned y=0; y<c.height; ++y)
        memcpy(dst+y700frame::cursorOffset(image)+y*erhaidpext::kCursorSide*4,
               src.glyph+y*src.glyphStride,size_t(row));
    return slot < 0 || y700_dp_window_publish(unsigned(slot));
}

bool decoderFailed() {
    bool error = false;
    for (unsigned i=0; i<(gTiming.dual?2u:1u); ++i) {
        const uint32_t reg = (i?kDma1:kDma0)+kUbwcError;
        if (mmioRd(reg) & ~ub::kErrorClear) {
            mmioWr(reg,ub::kErrorClear);
            note("UBWC error on DMA%u, refusing compressed frames until modeset",i);
            error = true;
        }
    }
    return error;
}

void stagePipe(uint32_t dma, uint32_t addr, const y700frame::Image &image) {
    if (image.tiled()) {
        if (!gScan.tiled) {
            for (auto w : ub::kPipeWords) mmioWr(dma+w.offset,w.value);
            // UBWC pixels have four components even when the linear fallback is RGB565.
            mmioWr(dma+kSrcFormat,(kFormatBgra & ~ub::kFormatFrameMask) | ub::kFormatFrameUbwc);
            mmioWr(dma+kOpMode,kOpModePeOverride | ub::kOpModeDecompress);
        }
        mmioWr(dma+kSrc2Addr,addr);
        mmioWr(dma+kYStride1,image.flagsPitch);
        mmioWr(dma+kYStride0,image.pitch);
        mmioWr(dma+kUbwcError,ub::kErrorClear);
    } else if (gScan.tiled) {
        programDma0(gTiming,dma);
    }
    // Both halves have a common metadata base and full-frame stride.
    // programDma0 already set source X to 0 / laneWidth at modeset.
    mmioWr(dma+kSrc0Addr,addr+uint32_t(image.flagsBytes));
}

bool stageFrame(uint32_t token, y700frame::Present &r)
{
    if (!runningLocked() || gTiming.width != r.width || gTiming.height != r.height) return false;
    const bool high = y700window::supported(r.width,r.height);
    if (high ? token != 0 || gTiming.doubleFrame() :
               !gTiming.doubleFrame() || gTiming.dual || gTiming.packed() ||
               !gTiming.validFrame(token) || token == gFrontPhys) return false;
    if (r.poll) return gScan.pending && (high || token == gScan.pending) && gScan.nextTiled == r.tiled;
    if (gScan.pending || !r.cursor.valid(r.width,r.height) || (r.cursor.width && (!r.tiled || !cursorFree())))
        return false;
    const bool dual = gTiming.dual;
    const uint32_t cursorFlush = dual ? (1u<<dma2.flushBit) : kDma1FlushBit;
    const uint32_t blend = kCtlFlushCtl | kLm4FlushBit | (dual ? kLm5FlushBit : 0u);
    const uint32_t mask = dmaFlush(dual) | (r.cursor.width || gScan.cursor ? blend : 0u);
    if (mmioRd(kCtl1+kCtlFlush) & (mask | (r.cursor.width ? cursorFlush : 0u))) return false;
    if (gScan.tiled && decoderFailed()) {
        gScan.disabled = r.decoderFault = true;
        if (r.tiled) {
            auto *stores = frameStores();
            if (!stores) return false;
            bzero(stores+(high ? 0 : token-kFbAddr32),size_t(gTiming.stride())*r.height);
            r.cursor = {};
            r.tiled = false;
        }
    }
    const auto image = r.tiled ? y700frame::native(r.width,r.height) : y700frame::Image{};
    if (r.tiled && (gScan.disabled || !sharedLayout() || !y700frame::backing(image,r.source.bytes))) {
        r.decoderFault = gScan.disabled;
        return false;
    }
    uint32_t addr = token;
    if (high) addr = r.tiled ? y700window::base(gFrontPhys == y700window::first ? 1 : 0) : kFbAddr32;
    if (addr == gFrontPhys || (r.tiled && !copyPayload(addr,r,image))) return false;
    if (!runningLocked() || (r.tiled && !sharedLayout())) return false;
    __asm__ volatile("dsb sy" ::: "memory");
    stagePipe(kDma0,addr,image);
    if (dual) stagePipe(kDma1,addr,image);
    if (r.cursor.width || gScan.cursor)
        cursorStage(addr+uint32_t(y700frame::cursorOffset(image)),r.cursor);
    gScan.pending = addr;
    gScan.nextTiled = r.tiled;
    gScan.nextCursor = r.cursor.width != 0;
    gScan.flush = mask | (gScan.nextCursor ? cursorFlush : 0u);
    mmioWr(kCtl1+kCtlFlush,gScan.flush);
    return true;
}

// CTL1 must latch all halves and the cursor in the same transaction.
// A mismatch leaves both buffers pinned until a later readback or stop.
bool frameLatched() {
    const bool dual = gTiming.dual;
    const auto image = gScan.nextTiled ? y700frame::native(gTiming.width,gTiming.height) : y700frame::Image{};
    const uint32_t format = gScan.nextTiled ? kFormatBgra | ub::kFormatFrameUbwc :
                            gTiming.packed() ? kFormat565 : kFormatBgra;
    const uint32_t active = pipes(dual) | (gScan.nextCursor ? (dual ? 4u : 2u) : 0u);
    if (mmioRd(kCtl1+kCtlPipeActive)!=active || mmioRd(kCtl1+kCtlFetchActive)!=active) return false;
    for (unsigned i=0; i<(dual?2u:1u); ++i) {
        const uint32_t dma=i?kDma1:kDma0;
        if (mmioRd(dma+kSrc0Addr) != gScan.pending+image.flagsBytes ||
            mmioRd(dma+kSrc2Addr) != (gScan.nextTiled?gScan.pending:0) ||
            mmioRd(dma+kYStride0) != (gScan.nextTiled?image.pitch:gTiming.stride()) ||
            mmioRd(dma+kYStride1) != image.flagsPitch || mmioRd(dma+kSrcFormat) != format ||
            mmioRd(dma+kSrcXy) != i*gTiming.laneWidth() ||
            bool(mmioRd(dma+kOpMode)&ub::kOpModeDecompress) != gScan.nextTiled) return false;
    }
    return !gScan.nextCursor ||
           mmioRd((dual?dma2.base:kDma1)+kSrc0Addr)==gScan.pending+y700frame::cursorOffset(image);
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
            if (!runningLocked() || !frameLatched()) return false;
            gFrontPhys = gScan.pending;
            r.latchedBase = gFrontPhys;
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
