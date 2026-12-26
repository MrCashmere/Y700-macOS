// SPDX-License-Identifier: LicenseRef-MITNC-1.0
// Same translation unit as DpuFlip.cpp, so the private bank and lock never
// escape the DPU driver. Only the single DP scanout owner borrows CPU bytes.
namespace sm8750dpu {
namespace {
struct DpMemory {
    IOBufferMemoryDescriptor *buffer[y700window::count]{};
    uint8_t *cpu[y700window::count]{};
    bool prepared[y700window::count]{};

    bool reserve(unsigned i, size_t bytes) {
        auto *md = IOBufferMemoryDescriptor::inTaskWithOptions(kernel_task,
            IOOptionBits(kIODirectionInOut) | IOOptionBits(kIOMemoryMapperNone),bytes,4096);
        buffer[i] = md;
        if (!md || md->getLength() != bytes || md->prepare() != kIOReturnSuccess) return false;
        prepared[i] = true;
        cpu[i] = static_cast<uint8_t *>(md->getBytesNoCopy());
        if (!cpu[i]) return false;
        bzero(cpu[i],bytes);
        return true;
    }
    bool allocate(unsigned i, unsigned n, uint64_t *pages) {
        unsigned count = 0;
        const char *why = nullptr;
        if (!prepared[i] || !listPages(buffer[i],pages,n,&count,&why) || count != n) return false;
        for (unsigned j=0; j<n; ++j)
            if (!aperturePage(pages[j])) return false;
        return true;
    }
    void release() {
        for (unsigned i=0; i<y700window::count; ++i) {
            if (prepared[i]) buffer[i]->complete();
            if (buffer[i]) buffer[i]->release();
        }
        *this = {};
    }
};
constinit DpMemory dpMemory;
bool canDisplay() {
    return __atomic_load_n(&gServing,__ATOMIC_ACQUIRE) &&
           !__atomic_load_n(&gPanelPaused,__ATOMIC_ACQUIRE);
}
} // namespace
} // namespace sm8750dpu

extern "C" uint8_t *y700_dp_window_begin(uint32_t w,uint32_t h,unsigned i) {
    using namespace sm8750dpu;
    IOLock *lock = __atomic_load_n(&gLock,__ATOMIC_ACQUIRE);
    if (!lock || i >= y700window::count || !y700window::supported(w,h)) return nullptr;
    // The DP scanout lock serializes reserve and retire. Do the large
    // allocations and zero-fill without blocking the panel's flip worker.
    if (!dpMemory.buffer[0]) {
        IOLockLock(lock);
        const bool live = canDisplay() && gFlipper.ubwcReady && !gFlipper.dpHeld &&
                          gFlipper.dpBankLive() && !(gFlipper.fsr() & smmu::kFsrFaults);
        IOLockUnlock(lock);
        if (!live) return nullptr;
        const auto image = y700frame::native(w,h);
        const size_t bytes = image.bytes+y700window::cursorBytes;
        if (!image.tiled() || bytes+4096*smmu::kGuardPages>y700window::span) return nullptr;
        for (unsigned slot=0; slot<y700window::count; ++slot)
            if (!dpMemory.reserve(slot,bytes)) {
                dpMemory.release();
                return nullptr;
            }
    }
    IOLockLock(lock);
    auto *bytes = canDisplay() && gFlipper.dpOpen(dpMemory,w,h) ? dpMemory.cpu[i] : nullptr;
    const bool unused = !gFlipper.dpHeld;
    IOLockUnlock(lock);
    if (unused) dpMemory.release();
    return bytes;
}

// The DP scanout lock also serializes allocation and release of these
// descriptors. Count their requested lengths, excluding producer surfaces.
extern "C" uint64_t y700_dp_pool_bytes() {
    uint64_t total = 0;
    for (auto *md : sm8750dpu::dpMemory.buffer)
        if (md) total += md->getLength();
    return total;
}

extern "C" bool y700_dp_window_publish(unsigned i) {
    using namespace sm8750dpu;
    IOLock *lock = __atomic_load_n(&gLock,__ATOMIC_ACQUIRE);
    if (!lock || i >= y700window::count || !dpMemory.cpu[i]) return false;
    // DP's scanout lock pins the pool through publish and the eventual
    // retirement. Keep the potentially long clean outside the panel lock.
    cleanRange(dpMemory.cpu[i],dpMemory.buffer[i]->getLength());
    IOLockLock(lock);
    const bool ok = canDisplay() && gFlipper.dpPages && gFlipper.dpBankLive() &&
                    !(gFlipper.fsr() & smmu::kFsrFaults);
    IOLockUnlock(lock);
    return ok;
}

extern "C" y700window::Pin y700_dp_pin(uint32_t w,uint32_t h,unsigned i,const y700window::Source *src) {
    using namespace sm8750dpu;
    IOLock *lock = __atomic_load_n(&gLock,__ATOMIC_ACQUIRE);
    if (!lock || !src) return y700window::Pin::blocked;
    IOLockLock(lock);
    const auto result = canDisplay() ? gFlipper.dpPin(w,h,i,*src) : y700window::Pin::blocked;
    IOLockUnlock(lock);
    return result;
}

extern "C" bool y700_dp_unpin(unsigned i) {
    using namespace sm8750dpu;
    IOLock *lock = __atomic_load_n(&gLock,__ATOMIC_ACQUIRE);
    if (!lock) return false;
    IOLockLock(lock);
    const bool ok = gFlipper.dpUnpin(i);
    IOLockUnlock(lock);
    return ok;
}

#ifdef Y700_TM03
extern "C" bool y700_dp_window_live(uint32_t addr, uint32_t w, uint32_t h) {
    using namespace sm8750dpu;
    IOLock *lock = __atomic_load_n(&gLock,__ATOMIC_ACQUIRE);
    if (!lock) return false;
    IOLockLock(lock);
    const bool live = gFlipper.dpWindowLive(addr,w,h);
    IOLockUnlock(lock);
    return live;
}
#endif

extern "C" bool y700_dp_windows_retire() {
    using namespace sm8750dpu;
    IOLock *lock = __atomic_load_n(&gLock,__ATOMIC_ACQUIRE);
    if (!lock) return !dpMemory.buffer[0] && !gFlipper.dpPinned();
    IOLockLock(lock);
    const bool ok = gFlipper.dpUnpin(0) && gFlipper.dpUnpin(1) && gFlipper.dpClose(dpMemory);
    IOLockUnlock(lock);
    return ok;
}
