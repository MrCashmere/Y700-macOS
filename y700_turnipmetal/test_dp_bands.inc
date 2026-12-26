// SPDX-License-Identifier: LicenseRef-MITNC-1.0
// A tiled frame may be followed by a base removal before the first band
// allocation. Exercise the fixed rows, the real page gate and the RPC.
static void removeLayer(const erhaidpext::Timing &m, bool cursor) {
    using namespace erhaidpext;
    NativeGopDisplay d;
    auto &dp = d.dp;
    dp.live.generation = 31;
    dp.live.count = 1;
    dp.live.activeId = m.id;
    dp.live.items[0] = m;
    std::vector<uint8_t> ram(kMappingBytes+32);
    d.fExtBufs[0] = ram.data()+16;
    d.fExtBufs[1] = d.fExtBufs[0]+(kFramebufferBPhys-kFramebufferPhys);
    d.externalPlugPoll();
    assert(d.fExtOnline && d.ensureBuffers() && live.size()==4);
    std::fill(ram.begin(),ram.end(),0x33);
    d.fExtTiled = d.fUnfinished = true;
    RowSource previous{};
    const uint32_t white = 0xffffffff;
    const RowSource glyph{reinterpret_cast<const uint8_t *>(&white),4,1,1,kFormatBGRA};
    d.fPipe.layers.surface[0] = &previous;
    SwapLayers off;
    off.mask = 3;
    off.surface[1] = cursor ? &glyph : nullptr;
    off.x1 = int32_t(m.width-1);
    off.y1 = int32_t(m.height-1);
    LayerChange change;
    const auto job = d.fPipe.swapJob(off,false,0,false,&change);
    Job retry;
    assert(change.baseOff && !d.fPipe.retryJob(true,&retry));
    const auto count = allocations;
    const auto issued = starts;
    bool flipped = false;
    const bool pair = d.externalDoubleActive();
    refuseMemory = true;
    if (pair) dp.present = d.kIOReturnNotReady;
    else dp.vbl = d.kIOReturnNotReady;
    d.runJob(job,true,true,&flipped);
    join();
    assert(d.fExtFront == 0 && d.fExtTiled && !flipped);
    assert(dp.presents==unsigned(pair) && dp.waits==unsigned(!pair));
    // A failed double-buffer present can have filled B. Single-page VBL
    // rejection must leave both aliases untouched.
    const auto end = pair ? d.fExtBufs[1] : ram.data()+ram.size();
    for (auto *p=ram.data(); p<end; ++p) assert(*p==0x33);
    dp.present = 0;
    dp.vbl = d.kIOReturnTimeout;
    d.runJob(job,true,true,&flipped);
    join();
    assert(dp.presents==1+unsigned(pair) && !d.fExtTiled && !d.fUnfinished);
    assert(!flipped && d.fExtFront==unsigned(pair) && d.fScanout==d.fExtBufs[d.fExtFront]);
    assert(count==allocations && issued==starts && live.size()==4);
    const auto total = m.width*m.height;
    for (uint32_t i=0; i<total; ++i) {
        const bool bright = cursor && i==total-1;
        if (rgb565(m.width,m.height))
            assert(reinterpret_cast<const uint16_t *>(d.fScanout)[i]==(bright ? 0xffff : 0));
        else
            assert(reinterpret_cast<const uint32_t *>(d.fScanout)[i]==(bright ? white : kBlack));
    }
    if (cursor) {
        const auto waits = dp.waits, flips = dp.presents;
        const auto *front = d.fScanout;
        auto pixel = [&](unsigned i) {
            if (rgb565(m.width,m.height)) return uint32_t(reinterpret_cast<const uint16_t *>(front)[i]);
            return reinterpret_cast<const uint32_t *>(front)[i] & 0xffffu;
        };
        SwapLayers move;
        move.mask = 2;
        move.x1 = 3;
        move.y1 = 2;
        move.surface[1] = &glyph;
        const auto j = d.fPipe.swapJob(move,false,0,false,&change);
        assert(j.kind==Job::kCursor && !j.base && j.overlay);
        assert(cursorDamage(d.fPanel.cursor,{3,2,1,1}).count==2);
        d.runJob(j,true,true,&flipped);
        join();
        assert(!pixel(total-1) && pixel(2*m.width+3)==0xffff);
        move.surface[1] = nullptr;
        const auto hide = d.fPipe.swapJob(move,false,0,false,&change);
        assert(hide.kind==Job::kCursor && !hide.base && !hide.overlay);
        d.runJob(hide,true,true,&flipped);
        join();
        assert(!pixel(2*m.width+3) && d.fPanel.cursor.empty());
        assert(waits==dp.waits && flips==dp.presents && front==d.fScanout);
        assert(count==allocations && issued==starts && live.size()==4);
    }
    refuseMemory = false;
    for (unsigned i=0; i<16; ++i) assert(ram[i]==0x33 && ram[ram.size()-1-i]==0x33);
    d.done();
    d.stopCopies();
    d.freeRows();
    assert(live.empty());
}

int main() {
    using namespace erhaidpext;
    NativeGopDisplay d;
    auto &dp = d.dp;
    auto &menu = dp.live;
    menu.generation = 41;
    for (auto [w,h] : {std::pair{2560u,1440u}, {3840u,2160u}, {1280u,720u}, {1920u,1080u}}) {
        auto &m = menu.items[menu.count++];
        m = kTimings[0];
        m.id = 1000+menu.count;
        m.width = w;
        m.height = h;
        m.refreshHz = w==2560 ? 240 : 60;
        for (bool cursor : {false,true}) removeLayer(m,cursor);
    }
    std::vector<uint8_t> ram(kMappingBytes+32,0x8d);
    d.fExtBufs[0] = ram.data()+16;
    d.fExtBufs[1] = d.fExtBufs[0]+(kFramebufferBPhys-kFramebufferPhys);
    auto select = [&](unsigned i) {
        auto &m = menu.items[i];
        if (d.fPlugged) {
            const auto requests = dp.requests;
            assert(d.set_digital_out_mode(d.kColorID,m.id)==0);
            assert(!d.fExtOnline && dp.requests==requests+1);
        }
        menu.activeId = m.id;
        d.externalPlugPoll();
        assert(d.fExtOnline && d.fDpAppliedTiming == m.id && d.fScanout == d.fExtBufs[0]);
        assert(d.fVideo.v_width == m.width && d.fVideo.v_height == m.height);
    };
    auto submit = [&](Job j) {
        bool flipped = false;
        d.runJob(j,true,true,&flipped);
        join();
        assert(!flipped);
    };
    auto next = [&] {
        Job j;
        Busy busy;
        assert(takeJob(d.fSlot,busy,&j) && j.kind == Job::kFull && j.refresh && j.last && j.frameAll);
        submit(j);
    };
    auto full = [&](RowSource &image,RowSource *cursor = nullptr) {
        d.fPipe.layers.surface[0] = &image;
        d.fPipe.layers.surface[1] = cursor;
        d.fPipe.layers.x1 = 12;
        d.fPipe.layers.y1 = 4;
        Job j;
        d.fPipe.snapshot(j);
        j.serial = ++d.fPipe.serial;
        j.content = ++d.fPipe.content;
        j.kind = Job::kFull;
        j.x1 = 12;
        j.y1 = 4;
        submit(j);
    };
    auto bgra = [](std::vector<uint32_t> &pixels,uint32_t w,uint32_t h) {
        return RowSource{reinterpret_cast<uint8_t *>(pixels.data()),w*4,w,h,kFormatBGRA};
    };
    constexpr uint32_t blue = 0xff217bef, white = 0xffffffff;
    std::vector<uint32_t> input(2560*1440,blue), glyph(8*8,white);
    RowSource qhd = bgra(input,2560,1440), pointer = bgra(glyph,8,8);
    select(0);
    assert(d.fRefreshHz == 240 && !d.externalDoubleActive() && d.fExtVblGate);
    assert(d.ensureBuffers() && live.size()==4);
    const auto fixed = live;
    refuseMemory = true;
    full(qhd,&pointer);
    refuseMemory = false;
    check(d.fUnfinished && !dp.waits && !starts && live==fixed,"no retry for first static swap");
    d.fPipe.pending = true;
    d.swap_begin_gated();
    assert(!d.fSlot.busy);
    d.fPipe.pending = false;
    d.swap_begin_gated();
    assert(d.fSlot.busy);
    next();
    assert(!d.fUnfinished);
    const auto warm = allocations;
    full(qhd,&pointer);
    fprintf(stderr,"QHD repeat allocations %u\n",allocations-warm);
    check(allocations == warm && live.size()==fixed.size()+1, "QHD repeat allocated");
    assert(!starts && dp.waits==2 && d.fExtVblWaits==2 && !dp.presents);
    const auto *a = reinterpret_cast<const uint32_t *>(d.fExtBufs[0]);
    assert(a[4*2560+12]==white && a[0]==blue && a[input.size()-1]==blue);

    // A far cursor move splits the front-page work into two rectangles.
    // The old path can fit one worker in this budget and then fail the other.
    Job move;
    d.fPipe.snapshot(move);
    move.kind = Job::kCursor;
    move.x1 = 712;
    move.y1 = 4;
    d.fPipe.layers.x1 = move.x1;
    move.serial = ++d.fPipe.serial;
    const auto before = ram;
    const auto heapBefore = live;
    const auto aborts = d.fRefreshAborts;
    refuseLock = true;
    allowance = 68*1024;
    submit(move);
    refuseLock = false;
    allowance = SIZE_MAX;
    fprintf(stderr,"cursor OOM changed pixels %d\n",ram!=before);
    check(d.fRefreshAborts==aborts+1 && ram==before && heapBefore==live,"partial cursor write on OOM");
    const auto previous = allocations;
    d.swap_begin_gated();
    check(d.fSlot.busy,"no retry for dropped cursor move");
    next();
    check(previous==allocations && a[4*2560+12]==blue && a[4*2560+712]==white, "old capacity not reusable");
    check(!d.fUnfinished && dp.waits==3,"cursor recovery did not present a full frame");
    full(qhd);

    // Switch to 4K with a retained QHD source, then grow to a scaled layout.
    // The real mode acknowledgement clears both aliases and queues a forced repaint.
    select(1);
    assert(d.fVideo.v_rowBytes==7680 && d.fVideo.v_depth==16 && d.fSlot.busy);
    const auto waits = dp.waits;
    const auto retries = d.fRetries;
    const auto cleared = ram;
    refuseMemory = true;
    next();
    refuseMemory = false;
    check(dp.waits==waits && ram==cleared && d.fUnfinished,"failed forced growth lost retry or changed scanout");
    d.swap_begin_gated();
    check(d.fSlot.busy && d.fRetries==retries+1,"no repaint queued for static desktop");
    if (errors) return 1;
    next();
    assert(!d.fUnfinished && dp.waits==waits+1 && !starts && d.fScanoutTarget==d.fExtBufs[0]);
    auto packed = [](uint32_t pixel) {
        return uint16_t(((pixel>>19)&31)*2048 + ((pixel>>10)&63)*32 + ((pixel>>3)&31));
    };
    const auto *out = reinterpret_cast<const uint16_t *>(d.fExtBufs[0]);
    for (size_t i=0; i<3840*2160; ++i) assert(out[i]==packed(blue));
    const auto peak = allocations;
    std::fill(input.begin(),input.end(),0xff2c3711);
    dp.vbl = d.kIOReturnNotReady;
    Job forced;
    assert(d.fPipe.forcedRefreshJob(&forced));
    submit(forced);
    assert(d.fUnfinished && out[0]==packed(blue));
    dp.vbl = d.kIOReturnTimeout;
    d.swap_begin_gated();
    next();
    assert(!d.fUnfinished && dp.waits==waits+3 && d.fExtVblWaits==waits+1);
    assert(out[0]==packed(input[0]) && out[3840*2160-1]==packed(input[0]));
    assert(allocations==peak && !dp.presents);
    dp.vbl = 0;
    std::vector<uint32_t> wide(3840*2160,blue);
    auto uhd = bgra(wide,3840,2160);
    full(uhd,&pointer);
    assert(out[4*3840+12]==packed(white) && out[4*3840+11]==packed(blue));
    assert(!starts && allocations==peak);
    d.fExtPending = {3840,2160};
    d.fExtPending.poll = true;
    dp.present = d.kIOReturnBusy;
    const auto pending = ram;
    full(uhd);
    bool copied = true;
    Plan p;
    p.rect[0] = panelRect(3840,2160);
    p.count=1; p.full=true;
    assert(d.draw(p,forced,uhd,&copied) && !copied && pending==ram && d.fUnfinished);
    dp.present = 0;
    full(uhd);
    assert(!d.fExtPending.poll && !d.fUnfinished);
    const auto vbls = dp.waits;
    // Retain the wider source across the reverse retime. A row sized
    // only for the new output would overflow before the first write.
    for (unsigned y=0; y<2160; ++y) std::fill_n(wide.data()+3840*y,1920,white);
    select(3);
    assert(d.fSlot.busy);
    next();
    assert(d.fExtFront==1 && d.fScanout==d.fExtBufs[1] && dp.waits==vbls);
    const auto *scaled = reinterpret_cast<const uint32_t *>(d.fScanout);
    for (unsigned y=0; y<1080; ++y)
        for (unsigned x=0; x<1920; ++x) assert(scaled[y*1920+x]==(x<960 ? white : blue));
    const auto initialPresents = dp.presents;

    // Reuse the same allocation when returning to two independent front/back pages.
    d.fPipe.layers = {};
    for (unsigned i : {2u,3u,2u}) {
        select(i);
        assert(d.externalDoubleActive() && !d.fExtVblGate);
        auto &m = menu.items[i];
        std::vector<uint32_t> small(m.width*m.height,blue);
        auto src = bgra(small,m.width,m.height);
        const auto launched = starts;
        full(src);
        assert(starts==launched+5 && !d.fExtPending.poll);
        assert(d.fExtFront==1 && d.fScanout==d.fExtBufs[1]);
        assert(!memcmp(d.fExtBufs[1],small.data(),small.size()*4));
        std::fill(small.begin(),small.end(),0xff076422);
        const auto reused = allocations;
        full(src);
        assert(d.fExtFront==0 && d.fScanout==d.fExtBufs[0] && reused==allocations);
        assert(!memcmp(d.fExtBufs[0],small.data(),small.size()*4));
        assert(reinterpret_cast<const uint32_t *>(d.fExtBufs[1])[0]==blue);
        d.fPipe.layers = {};
    }
    assert(dp.presents==initialPresents+6 && dp.waits==vbls);
    // Keep an actual band suspended between launch and its first read.
    // The real work-loop gate must not retime the busy copy thread.
    std::vector<uint32_t> source(1280*720,blue);
    auto frame = bgra(source,1280,720);
    Job active, displaced;
    active.kind = Job::kFull;
    active.base = &frame;
    active.serial = ++d.fPipe.serial;
    const auto requests = dp.requests;
    auto busy = [&] {
        assert(d.set_digital_out_mode(d.kColorID,menu.items[1].id)==d.kIOReturnBusy);
        assert(dp.requests==requests && d.fExtOnline && d.fVideo.v_width==1280 && d.fVideo.v_height==720);
    };
    d.fSubmittingSwaps = 1;
    busy();
    d.fSubmittingSwaps = 0;
    d.fInFlight.push({});
    busy();
    d.fInFlight = {};
    assert(offer(d.fSlot,active,&displaced)==Offer::Taken);
    busy();
    holdWorker = true;
    held = false;
    std::thread copier([&] {
        Job job;
        IOLockLock(d.fCopyLock);
        assert(takeJob(d.fSlot,d.fBusy,&job));
        IOLockUnlock(d.fCopyLock);
        submit(job);
        uint64_t done = 0;
        IOLockLock(d.fCopyLock);
        finishJob(d.fBusy,&done,0);
        IOLockUnlock(d.fCopyLock);
        assert(done==active.serial);
    });
    while (!held) std::this_thread::yield();
    const auto *pool = d.fBands;
    const auto bytes = pool->bytes;
    busy();
    assert(d.fBands==pool && d.fBands->bytes==bytes);
    holdWorker = false;
    copier.join();
    select(1);
    assert(d.fVideo.v_width==3840 && d.fBands==pool && d.fBands->bytes==bytes);
    dp.status = d.kIOReturnNotReady;
    d.externalPlugPoll();
    assert(!d.fExtOnline && !d.fPlugged);
    const auto unplugged = ram;
    full(uhd);
    assert(unplugged==ram);
    d.fPipe.layers = {};
    dp.status = 0;
    ++menu.generation;
    select(0);
    const auto capacity = allocations;
    full(qhd);
    assert(d.fScanout==d.fExtBufs[0] && allocations==capacity);
    for (unsigned i=0; i<16; ++i) assert(ram[i]==0x8d && ram[ram.size()-1-i]==0x8d);
    d.done();
    d.stopCopies();
    d.stopCopies();
    assert(live==fixed);
    d.freeRows();
    assert(live.empty());
    puts("PASS external staged bands, two-rect OOM, forced QHD-to-UHD repaint, 565, back pages and hotplug");
}
