// SPDX-License-Identifier: LicenseRef-MITNC-1.0
// Flipper methods. All table updates share the panel transaction lock.
// Lock order is DP scanout -> panel. The panel never waits for DP.
bool dpHeld = false, dpDeferredStop = false;
unsigned dpPages = 0;

#ifdef Y700_TM03
// Origin: yzddmr6/onepluspad-2pro-macos c7efd7cf8c7ebcf799753479950b35c6cbeeb72d, DpuFlip.h.
// Copyright (c) 2026 yzddMr6 and contributors (BSD-2-Clause-Patent).
// Both outputs use this Flipper under the same lock. MULTI leaves the first
// syndrome in place. Only the original restore paths acknowledge the bank.
bool faultSeen = false;
uint64_t panelFaults = 0, dpFaults = 0, unknownFaults = 0;
uint32_t fsr() {
    const uint32_t status = smmuOn ? hw.smmuRd(plan.cb + smmu::kFsr) : 0;
    if (!(status & smmu::kFsrFaults)) {
        faultSeen = false;
        return status;
    }
    if (status == ~0u || faultSeen) return status;
    faultSeen = true;
    const uint32_t hi = hw.smmuRd(plan.cb + smmu::kFarHi);
    const uint32_t lo = hw.smmuRd(plan.cb + smmu::kFarLo);
    const uint32_t syndrome = hw.smmuRd(plan.cb + smmu::kFsynr0);
    const char *window = "unknown";
    uint64_t *count = &unknownFaults;
    if (!hi && lo >= smmu::kWindowBase && lo < smmu::slotIova(smmu::kSlots)) {
        window = "panel";
        count = &panelFaults;
    } else if (!hi && lo >= smmu::kCursorWindowBase && lo < smmu::cursorSlotIova(smmu::kCursorSlots)) {
        window = "cursor";
        count = &panelFaults;
    } else if (!hi && lo >= y700window::first && lo < y700window::base(y700window::total)) {
        constexpr const char *names[] = {"copy0","copy1","direct0","direct1"};
        static_assert(sizeof(names)/sizeof(*names) == y700window::total);
        window = names[(lo-y700window::first)/y700window::span];
        count = &dpFaults;
    }
    ++*count;
    hw.note("SMMU fault window=%s fsr %08x far %08x%08x fsynr0 %08x (panel %llu DP %llu unknown %llu)",
            window,status,hi,lo,syndrome,(unsigned long long)panelFaults,
            (unsigned long long)dpFaults,(unsigned long long)unknownFaults);
    return status;
}

// Origin: yzddmr6/onepluspad-2pro-macos 2dded0f3deb0b197c9551da2c61c58c58b45e58d, DpuFlip.cpp.
// Like the root, these L3 pages live for the boot, independently of CTL1 leases.
bool dpAllocTables() {
    uint64_t *cpu = nullptr, pa = 0;
    if (!hw.allocDpTables(&cpu,&pa) || !cpu || !pa || (pa & 0x3fff) ||
        plan.pasize >= 6 || pa > (1ull << smmu::kPaBits[plan.pasize])-smmu::kDpTableBytes) return false;
    const auto end = pa+smmu::kDpTableBytes;
    if ((pa < tables.pa+smmu::kTableBytes && tables.pa < end) ||
        (pa < guardPa+4096ull*smmu::kGuardPages && guardPa < end)) return false;
    for (auto p=pa; p<end; p+=4096)
        if (!smmu::managedPage(p)) return false;
    tables.dpCpu = cpu;
    tables.dpPa = pa;
    return true;
}

// Keep the selected stream-match and routing words from the original survey.
// The same context bank number alone does not identify the same stream set.
uint32_t dpSmr = 0, dpS2cr = 0, dpSctlr = 0;
// Only a failed initial install may retry with the same reserved descriptors.
unsigned dpRetryPages = 0;

bool dpRememberRoute(const SmmuSurvey &survey) {
    for (unsigned i=0; i<survey.count; ++i) {
        const auto &entry = survey.found[i];
        if (entry.group != plan.group) continue;
        dpSmr = entry.smr;
        dpS2cr = entry.s2cr;
        return hw.smmuRd(smmu::smrOffset(plan.group)) == dpSmr &&
               hw.smmuRd(smmu::s2crOffset(plan.group)) == dpS2cr;
    }
    return false;
}
#endif

bool dpBankRouted() {
    if (!smmuOn || !plan.ok || !tables.cpu || !pages) return false;
    const auto smr = hw.smmuRd(smmu::smrOffset(plan.group));
    const auto route = hw.smmuRd(smmu::s2crOffset(plan.group));
#ifdef Y700_TM03
    if (smr != dpSmr || route != dpS2cr) return false;
#endif
    if (!(smr & (1u<<31)) || !smrCovers(smr,kStreamDpu) ||
        !smrCovers(smr,kStreamDpu | kStreamDpuMask) ||
        smrCovers(smr,kStreamDpuSecure) || ((route >> 16) & 3u) || (route & 255u) != plan.bank)
        return false;
    return true;
}

bool dpBankLive() {
#ifdef Y700_TM03
    if (!tables.dpCpu) return false;
#endif
    if (!dpBankRouted()) return false;
    SmmuIo io{hw};
    const auto have = smmu::readBank(io,plan.cb);
    const auto want = smmu::wantRegs(plan,found,tables.pa);
#ifdef Y700_TM03
    if (have.sctlr != dpSctlr) return false;
#endif
    return (have.sctlr & smmu::kSctlrM) && have.tcr == want.tcr &&
           have.ttbr0lo == want.ttbr0lo && have.ttbr0hi == want.ttbr0hi &&
           (plan.stage != smmu::Stage::s1 ||
            (have.tcr2 == want.tcr2 && have.mair0 == want.mair0));
}

bool dpSync() {
    SmmuIo io{hw};
    const auto before = hw.dpWrites();
    return smmu::tlbSync(io,plan.cb) && hw.dpWrites() == before+2;
}

uint64_t *dpPtes(unsigned i) {
#ifdef Y700_TM03
    return tables.dpCpu + i*y700window::ptes;
#else
    return tables.page(smmu::kDpFirstPage + i*y700window::l3);
#endif
}

bool dpInstall(unsigned i, unsigned n) {
#ifdef Y700_TM03
    if (!tables.dpCpu) return false;
#endif
    if (i >= y700window::total || !n || n > y700window::ptes-smmu::kGuardPages ||
        plan.pasize >= 6 || (guardPa & 0x3fff)) return false;
    auto *pte = dpPtes(i);
    const uint32_t va = y700window::base(i);
    const unsigned total = n+smmu::kGuardPages;
    auto pa = [&](unsigned j) -> uint64_t { return j < n ? pages[j] : guardPa+4096ull*(j-n); };
    for (unsigned j=0; j<total; ++j) {
        const uint64_t p = pa(j);
        if ((p & 4095) || (p >> smmu::kPaBits[plan.pasize]) || !smmu::managedPage(p) ||
            (j<n && p>=guardPa && p<guardPa+16384)) return false;
    }
    for (unsigned j=0; j<total; ++j)
        pte[j] = smmu::pageDesc(tables.stage,pa(j),false);
    hw.clean(pte,total*sizeof(*pte));
    // Check every PTE through the actual L1/L2 walk, not just the two ends.
    for (unsigned j=0; j<total; ++j) {
        const auto walk = smmu::lookup(tables,va+j*4096u);
        if (!walk.ok || walk.pa != pa(j)) return false;
    }
    return total == y700window::ptes || !smmu::lookup(tables,va+total*4096u).ok;
}

struct DpPin { void *surface = nullptr, *cookie = nullptr; };
DpPin dpPins[y700window::count]{};
bool dpPinned() const { return dpPins[0].cookie || dpPins[1].cookie; }

#ifdef Y700_TM03
// dpInstall already walked the full range. The scanout owner serializes
// changes to these slots. Recheck the lease and its boundaries after a
// delayed CTL1 latch without cleaning or invalidating a live translation.
bool dpWindowLive(uint32_t addr, uint32_t w, uint32_t h) {
    const int copy = y700window::index(addr), direct = y700window::directIndex(addr);
    if ((copy < 0 && direct < 0) || !y700window::supported(w,h) ||
        !dpBankLive() || (fsr() & smmu::kFsrFaults)) return false;
    const auto image = y700frame::native(w,h);
    const uint64_t bytes = image.bytes + (copy < 0 ? 0u : y700window::cursorBytes);
    if (!image.tiled() || !bytes || bytes % 4096 ||
        bytes + 4096*smmu::kGuardPages > y700window::span) return false;
    if (copy >= 0) {
        if (!dpHeld || dpPages != bytes/4096) return false;
    } else if (!dpPins[direct].cookie || !dpPins[direct].surface) return false;
    const auto end = addr + uint32_t(bytes);
    const auto guard = smmu::lookup(tables,end);
    return guard.ok && guard.pa == guardPa && smmu::lookup(tables,addr).ok &&
           smmu::lookup(tables,end-4096).ok;
}

// A failed restore can leave a mix of the boot and display registers.
// Do not retry over a new owner. Only touch the original context bank.
bool dpRestoreBank() {
    if (!dpBankRouted() || fsr() == ~0u) return false;
    SmmuIo io{hw};
    const auto before = smmu::readBank(io,plan.cb);
    const auto want = smmu::wantRegs(plan,found,tables.pa);
    const auto off = found.sctlr & ~smmu::kSctlrM;
    const bool s1 = plan.stage == smmu::Stage::s1;
    if ((before.sctlr != dpSctlr && before.sctlr != found.sctlr && before.sctlr != off) ||
        (before.ttbr0lo != want.ttbr0lo && before.ttbr0lo != found.ttbr0lo) ||
        (before.ttbr0hi != want.ttbr0hi && before.ttbr0hi != found.ttbr0hi) ||
        (before.tcr != want.tcr && before.tcr != found.tcr) ||
        (s1 && before.tcr2 != want.tcr2 && before.tcr2 != found.tcr2) ||
        (s1 && before.mair0 != want.mair0 && before.mair0 != found.mair0)) return false;
    io.wr(plan.cb+smmu::kSctlr,off);
    if (io.rd(plan.cb+smmu::kSctlr) != off) return false;
    smmu::clearFault(io,plan.cb);
    io.wr(plan.cb+smmu::kTtbr0Lo,found.ttbr0lo);
    io.wr(plan.cb+smmu::kTtbr0Hi,found.ttbr0hi);
    if (s1) {
        io.wr(plan.cb+smmu::kTcr2,found.tcr2);
        io.wr(plan.cb+smmu::kMair0,found.mair0);
    }
    io.wr(plan.cb+smmu::kTcr,found.tcr);
    const auto restored = smmu::readBank(io,plan.cb);
    if (restored.sctlr != off || restored.ttbr0lo != found.ttbr0lo ||
        restored.ttbr0hi != found.ttbr0hi || restored.tcr != found.tcr ||
        (s1 && (restored.tcr2 != found.tcr2 || restored.mair0 != found.mair0)) ||
        !dpSync() || !dpBankRouted() || (fsr() & smmu::kFsrFaults)) return false;
    if (found.sctlr != off) io.wr(plan.cb+smmu::kSctlr,found.sctlr);
    return io.rd(plan.cb+smmu::kSctlr) == found.sctlr;
}
#endif

bool dpFinishStop() {
    if (!dpDeferredStop || dpHeld || dpPinned()) return true;
#ifdef Y700_TM03
    if (smmuOn && !dpRestoreBank()) {
        hw.note("DP bank restore unconfirmed, retaining stop request");
        return false;
    }
    dpDeferredStop = smmuOn = false;
    return true;
#else
    dpDeferredStop = false;
    return smmuStop("DP stopped after panel revert");
#endif
}

// Only called for a never-submitted mapping, after a confirmed replacement,
// or after INTF0 has stopped. Keep both references on any uncertain sync.
bool dpUnpin(unsigned i) {
    if (i >= y700window::count) return false;
    auto &pin = dpPins[i];
    if (!pin.cookie) return dpFinishStop();
    if (!dpBankLive()) return false;
    auto *pte = dpPtes(y700window::count+i);
    for (unsigned j=0; j<y700window::ptes; ++j) pte[j]=0;
    hw.clean(pte,y700window::ptes*sizeof(*pte));
    if (!dpSync() || !dpBankLive()) return false;
    hw.dpUnuse(pin.surface);
    hw.surfaceRelease(pin.cookie);
    pin = {};
    return dpFinishStop();
}

y700window::Pin dpPin(uint32_t w,uint32_t h,unsigned i,const y700window::Source &src) {
    using y700window::Pin;
#ifdef Y700_TM03
    if (dpDeferredStop) return Pin::blocked;
#endif
    if (i >= y700window::count || dpPins[i].cookie || !y700window::supported(w,h) ||
        state != State::ready || !ubwcReady || !dpBankLive() || (fsr() & smmu::kFsrFaults))
        return Pin::blocked;
    const auto image = y700frame::native(w,h);
    const unsigned slot = y700window::count+i;
    for (unsigned j=0; j<y700window::ptes; ++j)
        if (dpPtes(slot)[j]) return Pin::blocked;
    if (!src.surface || !src.memory || !image.tiled() || ((image.bytes | src.offset) & 4095) ||
        !hw.dpUse(src.surface,src.memory)) return Pin::copy;
    Sm8750DpuFlipRequest r{};
    r.surface=src.surface;
    r.memory=src.memory;
    r.width=w;
    r.height=h;
    const uint64_t length=hw.surfaceLength(r);
    unsigned count=0;
    void *cookie=nullptr;
    const char *why=nullptr;
    if (src.offset > length || image.bytes > length-src.offset || length > smmu::kSlotBytes ||
        !hw.surfaceMap(r,pages,smmu::kSlotPages,&count,&cookie,&why)) {
        hw.dpUnuse(src.surface);
        return Pin::copy;
    }
    dpPins[i]={src.surface,cookie};
    const unsigned first=unsigned(src.offset/4096), n=unsigned(image.bytes/4096);
    if (first <= count && n <= count-first) {
        // Do not expose padding, other planes or pages preceding the metadata.
        for (unsigned j=0; j<n; ++j) pages[j]=pages[first+j];
        if (dpInstall(slot,n) && hw.surfaceCleanPhysical(dpPtes(slot),0,image.bytes) &&
            dpSync() && dpBankLive() && !(fsr() & smmu::kFsrFaults)) return Pin::ready;
    }
    if (!dpUnpin(i)) {
#ifdef Y700_TM03
        if (dpPins[i].cookie) return Pin::retained;
#endif
        return Pin::blocked;
    }
    return (fsr() & smmu::kFsrFaults) ? Pin::blocked : Pin::copy;
}

bool dpClearCopy() {
    // A failed sync quarantines the backing. Do not recycle or reinstall
    // pages while the old translations might still be cached.
    if (!dpBankLive()) return false;
    auto *first = dpPtes(0);
    const size_t bytes = y700window::count*y700window::ptes*sizeof(*first);
    for (size_t j=0; j<bytes/sizeof(*first); ++j) first[j]=0;
    hw.clean(first,bytes);
    return dpSync() && dpBankLive();
}

template<class Pool>
bool dpClose(Pool &pool) {
#ifdef Y700_TM03
    dpRetryPages = 0;
#endif
    if (!dpHeld) return dpFinishStop();
    dpPages = 0;
    if (!dpClearCopy()) return false;
    pool.release();
    dpHeld = false;
    return dpFinishStop();
}

template<class Pool>
bool dpOpen(Pool &pool, uint32_t w, uint32_t h) {
    if (!y700window::supported(w,h) || state != State::ready || !ubwcReady ||
        !dpBankLive() || (fsr() & smmu::kFsrFaults)) return false;
    const auto image = y700frame::native(w,h);
    const uint64_t bytes = image.bytes + y700window::cursorBytes;
    if (!image.tiled() || (bytes & 4095) || bytes+4096*smmu::kGuardPages > y700window::span)
        return false;
    const unsigned n = unsigned(bytes/4096);
#ifdef Y700_TM03
    if (dpDeferredStop) return false;
#endif
    if (dpHeld) {
        if (dpPages) return dpPages == n;
#ifdef Y700_TM03
        if (dpRetryPages != n || !dpClearCopy() || (fsr() & smmu::kFsrFaults)) return false;
        dpRetryPages = 0;
#else
        return false;
#endif
    }
    // These are the only entries this lease can modify.
    for (unsigned j=0; j<y700window::count*y700window::ptes; ++j)
        if (dpPtes(0)[j]) return false;
    dpHeld = true;
    auto rollback = [&] {
        dpClose(pool);
#ifdef Y700_TM03
        if (dpHeld) {
            dpRetryPages = n;
            hw.note("DP copy pool cleanup pending after failed install");
        }
#endif
        return false;
    };
    for (unsigned i=0; i<y700window::count; ++i)
        if (!pool.allocate(i,n,pages) || !dpInstall(i,n)) return rollback();
    if (!dpSync() || !dpBankLive() || (fsr() & smmu::kFsrFaults)) return rollback();
    dpPages = n;
    hw.note("Y700 DP UBWC %ux%u bank %u IOVAs %#x/%#x verified %u pages per slot + %u guard",
            w,h,plan.bank,y700window::first,y700window::base(1),n,smmu::kGuardPages);
    return true;
}
