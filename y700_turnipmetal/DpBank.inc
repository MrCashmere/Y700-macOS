// SPDX-License-Identifier: LicenseRef-MITNC-1.0
// Flipper methods. All table updates share the panel transaction lock.
// Lock order is DP scanout -> panel. The panel never waits for DP.
bool dpHeld = false, dpDeferredStop = false;
unsigned dpPages = 0;

bool dpBankLive() {
    if (!smmuOn || !plan.ok || !tables.cpu || !pages) return false;
    const auto smr = hw.smmuRd(smmu::smrOffset(plan.group));
    const auto route = hw.smmuRd(smmu::s2crOffset(plan.group));
    if (!(smr & (1u<<31)) || !smrCovers(smr,kStreamDpu) ||
        !smrCovers(smr,kStreamDpu | kStreamDpuMask) ||
        smrCovers(smr,kStreamDpuSecure) || ((route >> 16) & 3u) || (route & 255u) != plan.bank)
        return false;
    SmmuIo io{hw};
    const auto have = smmu::readBank(io,plan.cb);
    const auto want = smmu::wantRegs(plan,found,tables.pa);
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
    return tables.page(smmu::kDpFirstPage + i*y700window::l3);
}

bool dpInstall(unsigned i, unsigned n) {
    if (i >= y700window::count || !n || n > y700window::ptes-smmu::kGuardPages ||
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

template<class Pool>
bool dpClose(Pool &pool) {
    if (!dpHeld) return true;
    dpPages = 0;
    // A failed sync quarantines the backing. Retrying is safe, recycling the
    // pages while the old translations might be cached is not.
    if (!dpBankLive()) return false;
    auto *first = dpPtes(0);
    const size_t bytes = y700window::count*y700window::ptes*sizeof(*first);
    for (size_t j=0; j<bytes/sizeof(*first); ++j) first[j]=0;
    hw.clean(first,bytes);
    if (!dpSync()) return false;
    pool.release();
    dpHeld = false;
    if (dpDeferredStop) {
        dpDeferredStop = false;
        return smmuStop("DP stopped after panel revert");
    }
    return true;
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
    if (dpHeld) return dpPages == n;
    // These are the only entries this lease can modify.
    for (unsigned j=0; j<y700window::count*y700window::ptes; ++j)
        if (dpPtes(0)[j]) return false;
    dpHeld = true;
    for (unsigned i=0; i<y700window::count; ++i) {
        if (!pool.allocate(i,n,pages) || !dpInstall(i,n)) {
            dpClose(pool);
            return false;
        }
    }
    if (!dpSync() || !dpBankLive() || (fsr() & smmu::kFsrFaults)) {
        dpClose(pool);
        return false;
    }
    dpPages = n;
    hw.note("Y700 DP UBWC %ux%u bank %u IOVAs %#x/%#x verified %u pages per slot + %u guard",
            w,h,plan.bank,y700window::first,y700window::base(1),n,smmu::kGuardPages);
    return true;
}
