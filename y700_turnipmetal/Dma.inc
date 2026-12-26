// SPDX-License-Identifier: LicenseRef-MITNC-1.0
// CTL1 only. Keep the target through either a confirmed flip or the
// acknowledged stop of both INTF0 and CTL1.
namespace ub = sm8750dpu::ubwc;
enum class Stop : uint8_t { idle, clearing, retiring };
struct Scan {
    uint32_t pending = 0, flush = 0;
    bool tiled = false, cursor = false, disabled = false;
    bool nextTiled = false, nextCursor = false;
    bool windows = false;
    Stop stop = Stop::idle;
#ifdef Y700_TM03
    y700frame::Cursor pendingCursor{};
    bool warned = false;
    uint32_t retiring = 0;
#endif
} gScan;

bool validFront() {
    if (gScan.tiled && y700window::supported(gTiming.width,gTiming.height))
        return gScan.windows && (y700window::index(gFrontPhys) >= 0 || y700window::directIndex(gFrontPhys) >= 0);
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

constexpr uint32_t kCursorFormat = 0x000237ffu;
constexpr uint32_t cursorSource(bool dual) { return dual ? 0xc002u : 0xc001u; }

void cursorStage(uint32_t addr, y700frame::Cursor c)
{
    // Two source-split mixers use a single full-coordinate cursor, as on
    // the built-in panel. DMA1 belongs to the right image in that case.
    const bool dual = gTiming.dual;
    const uint32_t dma = dual ? dma2.base : kDma1;
    if (c.width) {
        const uint32_t size = (c.height << 16) | c.width;
        programDma0(gTiming,dma);
        mmioWr(dma+kSrcFormat, kCursorFormat);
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
        mmioWr(stage+kLmFgSrcSel, c.width ? cursorSource(dual) : kNoSource);
    }
    const auto active = pipes(dual) | (c.width ? (dual ? 4u : 2u) : 0u);
    mmioWr(kCtl1+kCtlFetchActive, active);
    mmioWr(kCtl1+kCtlPipeActive, active);
}

// The largest linear fallback ends before both cursor buffers. A borrowed
// IOSurface is read-only and has no writable cursor tail.
constexpr uint32_t directCursor(unsigned i) {
    return uint32_t(erhaidpext::kEnd-(y700window::count-i)*y700window::cursorBytes);
}
static_assert(erhaidpext::kFramebufferPhys + 3840ull*2160*2 <= directCursor(0));
static_assert(erhaidpext::kFramebufferPhys + 2560ull*1440*4 <= directCursor(0));
uint32_t cursorAddress(uint32_t addr,const y700frame::Image &image) {
    const int slot=y700window::directIndex(addr);
    return slot < 0 ? addr+uint32_t(y700frame::cursorOffset(image)) : directCursor(unsigned(slot));
}

#ifdef Y700_TM03
// Only never-submitted slots and confirmed former fronts may enter this
// mask. An unresolved CTL flush keeps both slots out of this retry path.
void retireSlot(unsigned i) {
    if (y700_dp_unpin(i)) {
        gScan.retiring &= ~(1u << i);
        return;
    }
    if (!(gScan.retiring & (1u << i)))
        note("DP IOSurface retirement failed, retrying before reuse");
    gScan.retiring |= 1u << i;
}
#endif

bool stagePayload(uint32_t addr, y700frame::Present &r, const y700frame::Image &image)
{
    const auto &src = r.source;
    const auto &c = r.cursor;
    const uint64_t row = uint64_t(c.width)*4;
    const int borrowed = y700window::directIndex(addr);
    if ((borrowed < 0 ? !src.base : !src.direct.surface || src.base) || src.bytes != image.bytes ||
        (c.width && (!src.glyph || src.glyphStride < row || src.glyphStride > UINT32_MAX ||
                     src.glyphBytes < (c.height-1)*src.glyphStride+row))) return false;
    uint8_t *dst = nullptr;
    const int slot = y700window::index(addr);
    if (borrowed >= 0) {
        gScan.windows = true;
        if (c.width) {
            auto *stores = frameStores();
            if (!stores) { r.retryCopy=true; return false; }
            dst = stores+(directCursor(unsigned(borrowed))-erhaidpext::kFramebufferPhys);
        }
        const auto pin = y700_dp_pin(r.width,r.height,unsigned(borrowed),&src.direct);
#ifdef Y700_TM03
        if (pin == y700window::Pin::retained) gScan.retiring |= 1u << unsigned(borrowed);
#endif
        r.retryCopy = pin == y700window::Pin::copy;
        if (pin != y700window::Pin::ready) return false;
    } else if (slot >= 0) {
        gScan.windows = true; // even a failed allocation may need deferred teardown
        dst = y700_dp_window_begin(r.width,r.height,unsigned(slot));
    } else if (gTiming.doubleFrame() && gTiming.validFrame(addr)) {
        auto *stores = frameStores();
        if (stores) dst = stores+(addr-erhaidpext::kFramebufferPhys);
    }
    if (borrowed < 0) {
        if (!dst) return false;
        memcpy(dst,src.base,size_t(image.bytes));
        dst += y700frame::cursorOffset(image);
    }
    for (unsigned y=0; y<c.height; ++y)
        memcpy(dst+y*erhaidpext::kCursorSide*4,
               src.glyph+y*src.glyphStride,size_t(row));
    return slot < 0 || y700_dp_window_publish(unsigned(slot));
}

enum class DecoderStatus { ok, fault, unreadable };
DecoderStatus decoderStatus() {
    const unsigned lanes = gTiming.dual ? 2u : 1u;
    unsigned faults = 0;
    // Sample both halves before acknowledging either. A transient lost
    // read must not discard the other half's real fault or blank the frame.
    for (unsigned i=0; i<lanes; ++i) {
        const uint32_t status = mmioRd((i?kDma1:kDma0)+kUbwcError);
#ifdef Y700_TM03
        if (status == UINT32_MAX) return DecoderStatus::unreadable;
#endif
        if (status & ~ub::kErrorClear) faults |= 1u << i;
    }
    for (unsigned i=0; i<lanes; ++i) {
        if (!(faults & (1u << i))) continue;
        mmioWr((i?kDma1:kDma0)+kUbwcError,ub::kErrorClear);
        note("UBWC error on DMA%u, refusing compressed frames until modeset",i);
    }
    return faults ? DecoderStatus::fault : DecoderStatus::ok;
}

void stagePipe(uint32_t dma, uint32_t addr, const y700frame::Image &image) {
    if (image.tiled()) {
        if (!gScan.tiled) {
            for (auto w : ub::kPipeWords) mmioWr(dma+w.offset,w.value);
            mmioWr(dma+kOpMode,kOpModePeOverride | ub::kOpModeDecompress);
        }
        // Match the panel path's order: commit the format after the
        // metadata, pixel address and both strides. Reassert it on every
        // compressed frame so a format latch cannot remain stale after
        // the first UBWC transition.
        mmioWr(dma+kSrc2Addr,addr);
        mmioWr(dma+kYStride1,image.flagsPitch);
        mmioWr(dma+kUbwcError,ub::kErrorClear);
        mmioWr(dma+kSrc0Addr,addr+uint32_t(image.flagsBytes));
        mmioWr(dma+kYStride0,image.pitch);
        // UBWC pixels have four components even when the linear fallback is RGB565.
        mmioWr(dma+kSrcFormat,(kFormatBgra & ~ub::kFormatFrameMask) | ub::kFormatFrameUbwc);
    } else {
        if (gScan.tiled) programDma0(gTiming,dma);
        // Both halves have a common metadata base and full-frame stride.
        // programDma0 already set source X to 0 / laneWidth at modeset.
        mmioWr(dma+kSrc0Addr,addr);
        // Commit the format after the address and stride on every frame, as
        // upstream does for both UBWC and plain rows. This keeps a format
        // latch from retaining the previous layout after a UBWC transition.
        mmioWr(dma+kYStride0,gTiming.stride());
        mmioWr(dma+kSrcFormat,gTiming.packed()?kFormat565:kFormatBgra);
    }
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
    const auto status = gScan.tiled ? decoderStatus() : DecoderStatus::ok;
    if (status == DecoderStatus::unreadable) return false;
    if (status == DecoderStatus::fault) {
        gScan.disabled = r.decoderFault = true;
        if (r.tiled) {
            auto *stores = frameStores();
            if (!stores) return false;
            bzero(stores+(high ? 0 : token-kFbAddr32),size_t(gTiming.stride())*r.height);
            r.cursor = {};
            r.tiled = false;
        }
    }
#ifdef Y700_TM03
    if (gScan.retiring) {
        for (unsigned i=0; i<y700window::count; ++i)
            if ((gScan.retiring & (1u << i)) && y700window::direct(i) != gFrontPhys) retireSlot(i);
        // A linear fallback does not use the direct windows.
        if (gScan.retiring && r.tiled) return false;
    }
#endif
    const auto image = r.tiled ? y700frame::native(r.width,r.height) : y700frame::Image{};
    if (r.tiled && (gScan.disabled || !sharedLayout() || !y700frame::backing(image,r.source.bytes))) {
        r.decoderFault = gScan.disabled;
        return false;
    }
    uint32_t addr = token;
    if (high) {
        const unsigned back = gFrontPhys == y700window::first || gFrontPhys == y700window::direct(0) ? 1 : 0;
        addr = !r.tiled ? kFbAddr32 : r.source.direct.surface ? y700window::direct(back) : y700window::base(back);
    }
    if (addr == gFrontPhys || (r.tiled && !stagePayload(addr,r,image))) return false;
    if (!runningLocked() || (r.tiled && !sharedLayout())) {
        const int slot = y700window::directIndex(addr);
#ifdef Y700_TM03
        if (slot >= 0) retireSlot(unsigned(slot));
#else
        if (slot >= 0) y700_dp_unpin(unsigned(slot));
#endif
        return false;
    }
    __asm__ volatile("dsb sy" ::: "memory");
    stagePipe(kDma0,addr,image);
    if (dual) stagePipe(kDma1,addr,image);
    if (r.cursor.width || gScan.cursor)
        cursorStage(cursorAddress(addr,image),r.cursor);
    gScan.pending = addr;
    gScan.nextTiled = r.tiled;
    gScan.nextCursor = r.cursor.width != 0;
#ifdef Y700_TM03
    gScan.pendingCursor = r.cursor; // geometry only, never borrow a pointer across polls
    gScan.warned = false;
#endif
    gScan.flush = mask | (gScan.nextCursor ? cursorFlush : 0u);
    mmioWr(kCtl1+kCtlFlush,gScan.flush);
    return true;
}

#ifdef Y700_TM03
bool intfEnabled() {
    const uint32_t en = mmioRd(kIntf0+kIntfEn);
    return en != UINT32_MAX && (en & 1u);
}

bool modeLatched(uint32_t dma, bool tiled) {
    const uint32_t op = mmioRd(dma+kOpMode);
    return op != UINT32_MAX && (op & kOpModePeOverride) &&
           bool(op & ub::kOpModeDecompress) == tiled;
}

bool cursorLatched(bool dual, const y700frame::Image &image) {
    if (!gScan.cursor && !gScan.nextCursor) return true;
    const uint32_t source = gScan.nextCursor ? cursorSource(dual) : kNoSource;
    for (unsigned i=0; i<(dual?2u:1u); ++i)
        if (mmioRd((i?kLm5:kLm4)+lmStage(1)+kLmFgSrcSel) != source) return false;
    if (!gScan.nextCursor) return true;
    const uint32_t dma = dual ? dma2.base : kDma1;
    const auto &c = gScan.pendingCursor;
    const uint32_t size = (c.height << 16) | c.width;
    return mmioRd(dma+kSrc0Addr) == cursorAddress(gScan.pending,image) &&
           mmioRd(dma+kSrcFormat) == kCursorFormat && mmioRd(dma+kUnpack) == kUnpackBgra &&
           mmioRd(dma+kYStride0) == erhaidpext::kCursorSide*4 && modeLatched(dma,false) &&
           mmioRd(dma+kSrcSize) == size && mmioRd(dma+kOutSize) == size &&
           !mmioRd(dma+kSrcXy) && mmioRd(dma+kOutXy) == ((c.y << 16) | c.x);
}
#endif

// CTL1 must latch all halves and the cursor in the same transaction.
// A mismatch leaves both buffers pinned until a later readback or stop.
bool frameLatched() {
    const bool dual = gTiming.dual;
    const auto image = gScan.nextTiled ? y700frame::native(gTiming.width,gTiming.height) : y700frame::Image{};
    const uint32_t format = gScan.nextTiled ? kFormatBgra | ub::kFormatFrameUbwc :
                            gTiming.packed() ? kFormat565 : kFormatBgra;
    static_assert(ub::kPipeWords[0].offset == kUnpack);
    const uint32_t unpack = gScan.nextTiled ? ub::kPipeWords[0].value :
                            gTiming.packed() ? kUnpack565 : kUnpackBgra;
    const uint32_t active = pipes(dual) | (gScan.nextCursor ? (dual ? 4u : 2u) : 0u);
#ifdef Y700_TM03
    const uint32_t left = gTiming.hSync + gTiming.hbp;
    const uint32_t window = ((left + gTiming.intfWidth() - 1u) << 16) | left;
    if (mmioRd(kCtl1+kCtlIntfActive)!=kIntf0ActiveBit || mmioRd(kCtl1+kCtlLayerActive)!=layers(dual) ||
        mmioRd(kCtl1+kCtlIntfMaster) || (mmioRd(kIntf0+kIntfMux)&15u)!=kLmIdx ||
        mmioRd(kIntf0+kIntfConfig2)!=(gPair.owned ? kDscConfig : config2(gTiming)) ||
        mmioRd(kIntf0+kIntfDataHctl)!=(gPair.owned ? kDscWindow : window) ||
        mmioRd(kIntf0+kIntfActiveDataHctl))
        return false;
    if (gScan.nextTiled && !sharedLayout()) return false;
    if (dual) {
        // Link DSC bypasses MERGE_2. Check CTL1 routing without touching
        // the encoder register bank on each frame.
        if (mmioRd(kCtl1+kDscActive) != (gPair.owned ? kPair : 0u) ||
            mmioRd(kCtl1+kMergeActive) != (gPair.owned ? 0u : kMerge2Bit) ||
            mmioRd(kMerge2+kMergeMode) != (gPair.owned ? 0u : kHorizontal)) return false;
    } else if (gPair.owned || mmioRd(kCtl1+kDscActive) || mmioRd(kCtl1+kMergeActive)) return false;
#endif
    if (mmioRd(kCtl1+kCtlPipeActive)!=active || mmioRd(kCtl1+kCtlFetchActive)!=active) return false;
    for (unsigned i=0; i<(dual?2u:1u); ++i) {
        const uint32_t dma=i?kDma1:kDma0;
        if (mmioRd(dma+kSrc0Addr) != gScan.pending+image.flagsBytes ||
            mmioRd(dma+kSrc2Addr) != (gScan.nextTiled?gScan.pending:0) ||
            mmioRd(dma+kYStride0) != (gScan.nextTiled?image.pitch:gTiming.stride()) ||
            mmioRd(dma+kYStride1) != image.flagsPitch || mmioRd(dma+kSrcFormat) != format ||
            mmioRd(dma+kUnpack) != unpack ||
            mmioRd(dma+kSrcXy) != i*gTiming.laneWidth()) return false;
#ifdef Y700_TM03
        const uint32_t lm = i ? kLm5 : kLm4;
        const uint32_t mode = mmioRd(lm+kLmOpMode);
        if (mode==UINT32_MAX || (mode>>31) != i || mmioRd(lm+kLmOutSize)!=gTiming.size() ||
            mmioRd(lm+lmStage(0)+kLmFgSrcSel)!=(dual ? 0x0100u : kStage0Source)) return false;
        if (mmioRd(dma+kSrcSize) != gTiming.size() || mmioRd(dma+kOutSize) != gTiming.size() ||
            mmioRd(dma+kOutXy) != i*gTiming.laneWidth() || !modeLatched(dma,gScan.nextTiled)) return false;
#else
        if (bool(mmioRd(dma+kOpMode)&ub::kOpModeDecompress) != gScan.nextTiled) return false;
#endif
    }
#ifdef Y700_TM03
    if (!cursorLatched(dual,image)) return false;
    if (gScan.nextTiled && y700window::supported(gTiming.width,gTiming.height)) {
        if (!y700_dp_window_live(gScan.pending,gTiming.width,gTiming.height)) return false;
        // The panel transaction lock may have delayed this poll.
        return runningLocked() && sharedLayout();
    }
    return true;
#else
    return !gScan.nextCursor ||
           mmioRd((dual?dma2.base:kDma1)+kSrc0Addr)==cursorAddress(gScan.pending,image);
#endif
}

bool presentLocked(uint32_t addr, y700frame::Present &r)
{
    r.queued = r.decoderFault = r.retryCopy = false;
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
            if (!frameLatched()) {
#ifdef Y700_TM03
                if (!gScan.warned) note("DP latch readback mismatch, retaining both slots");
                gScan.warned = true;
#endif
                return false;
            }
            const int old = y700window::directIndex(gFrontPhys);
            gFrontPhys = gScan.pending;
            r.latchedBase = gFrontPhys;
            r.poolBytes = gScan.windows ? y700_dp_pool_bytes() : 0;
            gScan.tiled = gScan.nextTiled;
            gScan.cursor = gScan.nextCursor;
            gScan.pending = 0;
            r.queued = false;
#ifdef Y700_TM03
            if (old >= 0) retireSlot(unsigned(old));
#else
            if (old >= 0 && !y700_dp_unpin(unsigned(old))) {
                gScan.disabled = true;
                note("DP IOSurface retirement failed, holding mapping until stop");
            }
#endif
            return true;
        }
        if (r.poll || r.latchUs >= gTiming.waitLimitUs()) break;
        if (r.latchUs + 2000 < gTiming.waitLimitUs()) IOSleep(1);
        else IODelay(20);
    }
    return false;
}
