// SPDX-License-Identifier: BSD-2-Clause-Patent
// Lenovo Legion Y700 Gen 4 (TB322FU / SM8750) microSD / TF Card Driver (SDCC2 / SDHCI-MSM v5)
// Freestanding arm64e kernel overlay linked into NativeRamBlock. Zero C++ virtual calls (100% PAC-safe).

#include "sdhc_hw.h"

#include <stddef.h>
#include <stdint.h>

using namespace y700_sdhc;

// ---------------------------------------------------------------------------
// Direct XNU / IOKit Kernel Symbol Bindings (all verified in macOS 27.3 KC)
// ---------------------------------------------------------------------------
struct IOStorageCompletion {
    void* target;
    void* action;
    void* parameter;
};

struct IOStorageAttributes;

extern "C" {
int      sm8750_rpmh_write(uint32_t state, uint32_t addr, uint32_t data) __asm__("_sm8750_rpmh_write");
int      sm8750_sdam_read8(uint16_t ppid, uint8_t reg, uint8_t* val) __asm__("_sm8750_sdam_read8");
int      kernel_thread_start(void* signedFn, void* arg, void** newThread) __asm__("_kernel_thread_start");
void     thread_deallocate(void* thread) __asm__("_thread_deallocate");
void     thread_set_thread_name(void* thread, const char* name) __asm__("_thread_set_thread_name");

void*    IOLockAlloc(void) __asm__("_IOLockAlloc");
void     IOLockLock(void* lock) __asm__("_IOLockLock");
void     IOLockUnlock(void* lock) __asm__("_IOLockUnlock");
void     lck_mtx_unlock(void* lock) __asm__("_lck_mtx_unlock");
void     IODelay(unsigned microseconds) __asm__("_IODelay");
void     IOSleep(unsigned milliseconds) __asm__("_IOSleep");
void     IOLog(const char* fmt, ...) __asm__("_IOLog");

uint64_t mach_absolute_time(void) __asm__("_mach_absolute_time");
void     absolutetime_to_nanoseconds(uint64_t abstime, uint64_t* result) __asm__("_absolutetime_to_nanoseconds");

void*    ioDevMemWithRange(uint64_t addr, uint64_t len) __asm__("__ZN14IODeviceMemory9withRangeEyy");
void*    ioMemDescMap(void* self, uint32_t options) __asm__("__ZN18IOMemoryDescriptor3mapEj");
uint64_t ioMemMapGetVaddr(void* self) __asm__("__ZN11IOMemoryMap17getVirtualAddressEv");
uint64_t ioMemDescReadBytes(void* self, uint64_t offset, void* bytes, uint64_t length) __asm__("__ZN18IOMemoryDescriptor9readBytesEyPvy");
uint64_t ioMemDescWriteBytes(void* self, uint64_t offset, const void* bytes, uint64_t length) __asm__("__ZN18IOMemoryDescriptor10writeBytesEyPKvy");
uint64_t ioMemDescGetLength(const void* self) __asm__("__ZNK18IOMemoryDescriptor9getLengthEv");
uint32_t ioMemDescGetDirection(const void* self) __asm__("__ZNK18IOMemoryDescriptor12getDirectionEv");
void     ioStorageComplete(IOStorageCompletion* c, int32_t status, uint64_t actualBytes) __asm__("__ZN9IOStorage8completeEP19IOStorageCompletioniy");

void     osObjRelease(const void* self) __asm__("__ZNK8OSObject7releaseEv");
void*    osDictWithCapacity(uint32_t cap) __asm__("__ZN12OSDictionary12withCapacityEj");
bool     osDictSetObject(void* self, const char* key, const void* obj) __asm__("__ZN12OSDictionary9setObjectEPKcPK15OSMetaClassBase");
void*    osStringWithCString(const char* s) __asm__("__ZN8OSString11withCStringEPKc");

bool     ioRegSetPropertyObj(void* self, const char* key, void* obj) __asm__("__ZN15IORegistryEntry11setPropertyEPKcP8OSObject");
bool     ioRegSetPropertyStr(void* self, const char* key, const char* val) __asm__("__ZN15IORegistryEntry11setPropertyEPKcS1_");
void     ioRegSetName(void* self, const char* name, const void* plane) __asm__("__ZN15IORegistryEntry7setNameEPKcPK15IORegistryPlane");

void*    ioSvcGetProvider(const void* self) __asm__("__ZNK9IOService11getProviderEv");
bool     ioSvcAttach(void* self, void* provider) __asm__("__ZN9IOService6attachEPS_");
bool     ioSvcStart(void* self, void* provider) __asm__("__ZN9IOService5startEPS_");
void     ioSvcRegisterService(void* self, uint32_t options) __asm__("__ZN9IOService15registerServiceEj");
int32_t  ioSvcMessageClients(void* self, uint32_t type, void* arg, uintptr_t argSize) __asm__("__ZN9IOService14messageClientsEjPvm");

bool     ioBlockDevInit(void* self, void* props) __asm__("__ZN20IOBlockStorageDevice4initEP12OSDictionary");

void*    nativeProjectDiskAlloc(const void* meta) __asm__("__ZNK17NativeProjectDisk9MetaClass5allocEv");
extern const char gNativeProjectDiskMeta __asm__("__ZN17NativeProjectDisk10gMetaClassE");
void     nativeRamBlockJoinPower(void* self) __asm__("__ZN14NativeRamBlock9joinPowerEv");
}

// ---------------------------------------------------------------------------
// IOKit Return & Message Constants (verified directly in macOS 27.3 KC)
// ---------------------------------------------------------------------------
static constexpr int32_t  kIOReturnSuccess          = 0;
static constexpr int32_t  kIOReturnBadArgument      = static_cast<int32_t>(0xe00002c2U);
static constexpr int32_t  kIOReturnUnsupported      = static_cast<int32_t>(0xe00002c7U);
static constexpr int32_t  kIOReturnNoMedia          = static_cast<int32_t>(0xe00002e4U);
static constexpr int32_t  kIOReturnIOError          = static_cast<int32_t>(0xe00002caU);

static constexpr uint32_t kIODirectionIn            = 1; // Device -> Host (Read)
static constexpr uint32_t kIODirectionOut           = 2; // Host -> Device (Write)

static constexpr uint32_t kIOMessageMediaStateHasChanged = 0xe0010001u;
static constexpr uintptr_t kIOMediaStateOffline     = 0;
static constexpr uintptr_t kIOMediaStateOnline      = 1;

static constexpr uint32_t kMaxChunkBlocks           = 128; // 64 KiB static bounce buffer
static constexpr uint32_t kBlockSize                = 512;

namespace {

// ---------------------------------------------------------------------------
// Global Driver State
// ---------------------------------------------------------------------------
struct SdhcState {
    void*     lock            = nullptr;
    void*     provider        = nullptr;
    void*     disk            = nullptr; // Our NativeProjectDisk instance (sizeBytes == 0)

    uintptr_t gccBase         = 0;
    uintptr_t tlmmSdcc2Base   = 0;
    uintptr_t tlmmCdBase      = 0;
    uintptr_t sdhciBase       = 0;

    uint32_t  vddAddr         = 0; // RPMh VRM address for ldob9
    uint32_t  vddIoAddr       = 0; // RPMh VRM address for ldob8

    bool      hwMapped        = false;
    bool      clocksOn        = false;
    bool      suspended       = false;
    bool      hwQuiesced      = false;
    bool      wasPresentBeforeSleep = false;
    volatile uint32_t suspending = 0;
    bool      cardPresent     = false;
    bool      userEjected     = false;
    bool      sdhc            = false;
    bool      highSpeed       = false;
    uint32_t  rca             = 0;
    uint32_t  busClockHz      = 0;
    uint64_t  totalSectors    = 0;
    uint8_t   cidMid          = 0;
    char      cidPnm[6]       = {};
    char      productStr[32]  = "Legion Y700 TF Card";
    uint16_t  hostVer         = 0;
    uint32_t  mciVer          = 0;
    uint32_t  cdIoLast        = 0;
    uint16_t  mbrSig          = 0;
    uint8_t   busBits         = 0;
    const char* lastStep      = "init";
    uint32_t  lastErr         = 0;
    uint64_t  ioReads         = 0;
    uint64_t  ioWrites        = 0;
    uint64_t  ioErrors        = 0;
    char      statusBuf[256]  = {};
    char      sdamBuf[128]    = {};
};

static SdhcState gSd;
alignas(64) static uint8_t gIoBuf[kMaxChunkBlocks * kBlockSize];
static int gStarted = 0;

// ---------------------------------------------------------------------------
// Low-level MMIO & Timing Helpers
// ---------------------------------------------------------------------------
static inline uint64_t nowMs() {
    uint64_t ns = 0;
    absolutetime_to_nanoseconds(mach_absolute_time(), &ns);
    return ns / 1000000ULL;
}

static inline uint32_t rd32(uintptr_t base, uint32_t off) {
    uint32_t v = *reinterpret_cast<volatile uint32_t*>(base + off);
    __asm__ volatile("dsb ld" ::: "memory");
    return v;
}

static inline uint16_t rd16(uintptr_t base, uint32_t off) {
    uint16_t v = *reinterpret_cast<volatile uint16_t*>(base + off);
    __asm__ volatile("dsb ld" ::: "memory");
    return v;
}

static inline uint8_t rd8(uintptr_t base, uint32_t off) {
    uint8_t v = *reinterpret_cast<volatile uint8_t*>(base + off);
    __asm__ volatile("dsb ld" ::: "memory");
    return v;
}

static inline void wr32(uintptr_t base, uint32_t off, uint32_t v) {
    __asm__ volatile("dsb st" ::: "memory");
    *reinterpret_cast<volatile uint32_t*>(base + off) = v;
    __asm__ volatile("dsb sy" ::: "memory");
}

static inline void wr16(uintptr_t base, uint32_t off, uint16_t v) {
    __asm__ volatile("dsb st" ::: "memory");
    *reinterpret_cast<volatile uint16_t*>(base + off) = v;
    __asm__ volatile("dsb sy" ::: "memory");
}

static inline void wr8(uintptr_t base, uint32_t off, uint8_t v) {
    __asm__ volatile("dsb st" ::: "memory");
    *reinterpret_cast<volatile uint8_t*>(base + off) = v;
    __asm__ volatile("dsb sy" ::: "memory");
}

// kIOMapAnywhere (0x00000001) | kIOMapInhibitCache (0x00000400)
static constexpr uint32_t kMapUncached = 0x00000401u;

static uintptr_t mapPhys(uint64_t phys, uint64_t size, void** mapKeep = nullptr) {
    void* mem = ioDevMemWithRange(phys, size);
    if (!mem) return 0;
    void* map = ioMemDescMap(mem, kMapUncached);
    osObjRelease(mem);
    if (!map) return 0;
    uintptr_t va = static_cast<uintptr_t>(ioMemMapGetVaddr(map));
    if (mapKeep) {
        *mapKeep = map;
    }
    // Intentionally keep mapping alive for driver lifetime if mapKeep == nullptr.
    return va;
}

// Sign a kernel thread continuation pointer for arm64e XNU (IA key, discriminator 0xd507).
static inline void* signThreadContinue(void (*fn)(void*, int)) {
    register void* ptr __asm__("x16") = reinterpret_cast<void*>(fn);
    register uint64_t disc __asm__("x17") = 0xd507ULL;
    __asm__ volatile("pacia %0, %1" : "+r"(ptr) : "r"(disc));
    return ptr;
}

// ---------------------------------------------------------------------------
// RPMh Regulator Control (ldob9 = VDD 2.96V, ldob8 = VDD-IO 2.96V)
// ---------------------------------------------------------------------------
static bool lookupRegulators() {
    void* cmdDbMap = nullptr;
    uintptr_t va = mapPhys(kCmdDbPhys, kCmdDbSize, &cmdDbMap);
    if (!va) {
        IOLog("Y700Sdhc: failed to map cmd-db @ 0x%llx\n", kCmdDbPhys);
        return false;
    }
    const void* base = reinterpret_cast<const void*>(va);
    gSd.vddAddr   = cmdDbLookup(base, static_cast<size_t>(kCmdDbSize), "ldob9");
    gSd.vddIoAddr = cmdDbLookup(base, static_cast<size_t>(kCmdDbSize), "ldob8");
    osObjRelease(cmdDbMap);
    IOLog("Y700Sdhc: cmd-db vdd(ldob9)=0x%x vdd-io(ldob8)=0x%x\n", gSd.vddAddr, gSd.vddIoAddr);
    return gSd.vddAddr != 0 && gSd.vddIoAddr != 0;
}

static bool setRail(uint32_t addr, uint32_t mv, bool enable) {
    if (!addr) return false;
    if (enable) {
        int r1 = sm8750_rpmh_write(kRpmhStateActive, addr + kVrmRegVoltage, mv);
        int r2 = sm8750_rpmh_write(kRpmhStateActive, addr + kVrmRegMode, kVrmModeNpm);
        int r3 = sm8750_rpmh_write(kRpmhStateActive, addr + kVrmRegEnable, 1);
        if (r1 || r2 || r3) {
            IOLog("Y700Sdhc: rpmh on addr=0x%x err=(%d,%d,%d)\n", addr, r1, r2, r3);
            return false;
        }
    } else {
        int r = sm8750_rpmh_write(kRpmhStateActive, addr + kVrmRegEnable, 0);
        if (r) {
            IOLog("Y700Sdhc: rpmh off addr=0x%x err=%d\n", addr, r);
            return false;
        }
    }
    return true;
}

static void powerRailsOn() {
    setRail(gSd.vddAddr, kVddMv, true);
    setRail(gSd.vddIoAddr, kVddIoMv, true);
    IOSleep(15);
    wr32(gSd.tlmmSdcc2Base, 0, kTlmmSdcc2On);
    IOSleep(2);
}

static void powerRailsOff() {
    wr32(gSd.tlmmSdcc2Base, 0, kTlmmSdcc2Off);
    setRail(gSd.vddIoAddr, kVddIoMv, false);
    setRail(gSd.vddAddr, kVddMv, false);
    IOSleep(25);
}

static void fmtAppendStr(char*& p, char* end, const char* s) {
    if (!s) return;
    while (*s && p + 1 < end) *p++ = *s++;
}

static void fmtAppendHex(char*& p, char* end, uint64_t v) {
    static constexpr char kHex[] = "0123456789abcdef";
    char tmp[16];
    int n = 0;
    if (v == 0) tmp[n++] = '0';
    while (v > 0 && n < 16) { tmp[n++] = kHex[v & 0xfu]; v >>= 4; }
    while (n > 0 && p + 1 < end) *p++ = tmp[--n];
}

static void fmtAppendDec(char*& p, char* end, uint64_t v) {
    char tmp[24];
    int n = 0;
    if (v == 0) tmp[n++] = '0';
    while (v > 0 && n < 24) { tmp[n++] = static_cast<char>('0' + (v % 10u)); v /= 10u; }
    while (n > 0 && p + 1 < end) *p++ = tmp[--n];
}

static void publishDiagProperty() {
    if (!gSd.disk) return;
    char* p = gSd.statusBuf;
    char* end = gSd.statusBuf + sizeof(gSd.statusBuf);
    fmtAppendStr(p, end, gSd.cardPresent ? "READY" : "OFFLINE");
    fmtAppendStr(p, end, " step="); fmtAppendStr(p, end, gSd.lastStep);
    fmtAppendStr(p, end, " err=0x"); fmtAppendHex(p, end, gSd.lastErr);
    fmtAppendStr(p, end, " cdIo=0x"); fmtAppendHex(p, end, gSd.cdIoLast);
    fmtAppendStr(p, end, " vdd=0x"); fmtAppendHex(p, end, gSd.vddAddr);
    fmtAppendStr(p, end, " vio=0x"); fmtAppendHex(p, end, gSd.vddIoAddr);
    fmtAppendStr(p, end, " ver=0x"); fmtAppendHex(p, end, gSd.hostVer);
    fmtAppendStr(p, end, " mci=0x"); fmtAppendHex(p, end, gSd.mciVer);
    if (gSd.cardPresent) {
        fmtAppendStr(p, end, " mid=0x"); fmtAppendHex(p, end, gSd.cidMid);
        fmtAppendStr(p, end, " pnm="); fmtAppendStr(p, end, gSd.cidPnm);
        fmtAppendStr(p, end, " sec="); fmtAppendDec(p, end, gSd.totalSectors);
        fmtAppendStr(p, end, " w="); fmtAppendDec(p, end, gSd.busBits);
        fmtAppendStr(p, end, "b mhz="); fmtAppendDec(p, end, gSd.busClockHz / 1000000u);
        fmtAppendStr(p, end, " mbr=0x"); fmtAppendHex(p, end, gSd.mbrSig);
    }
    *p = '\0';
    ioRegSetPropertyStr(gSd.disk, "Y700SdhcInfo", gSd.statusBuf);
    if (gSd.sdamBuf[0]) {
        ioRegSetPropertyStr(gSd.disk, "Y700SdamSleep", gSd.sdamBuf);
    }
}

static void captureBootSdamSleepForensics() {
    uint8_t b[8] = {};
    for (unsigned i = 0; i < 8; ++i) {
        if (sm8750_sdam_read8(0x071u, static_cast<uint8_t>(0x68u + i), &b[i]) != 0) {
            b[i] = 0xffu;
        }
    }
    const uint16_t elapsed = static_cast<uint16_t>(b[0] | (b[1] << 8));
    const uint16_t polls   = static_cast<uint16_t>(b[2] | (b[3] << 8));
    const uint16_t irq     = static_cast<uint16_t>(b[4] | (b[5] << 8));
    const uint8_t  reason  = b[6] & 0x0fu;
    const uint8_t  rcause  = (b[6] >> 4) & 0x0fu;
    const uint8_t  flags   = b[7];
    char* p = gSd.sdamBuf;
    char* end = gSd.sdamBuf + sizeof(gSd.sdamBuf);
    fmtAppendStr(p, end, "raw=");
    for (unsigned i = 0; i < 8; ++i) {
        if (b[i] < 16) fmtAppendStr(p, end, "0");
        fmtAppendHex(p, end, b[i]);
    }
    fmtAppendStr(p, end, " elapsed="); fmtAppendDec(p, end, elapsed);
    fmtAppendStr(p, end, "s polls=");  fmtAppendDec(p, end, polls);
    fmtAppendStr(p, end, " irq=");     fmtAppendDec(p, end, irq);
    fmtAppendStr(p, end, " rsn=");     fmtAppendDec(p, end, reason);
    fmtAppendStr(p, end, " rc=0x");    fmtAppendHex(p, end, rcause);
    fmtAppendStr(p, end, " flg=0x");   fmtAppendHex(p, end, flags);
    *p = '\0';
    IOLog("Y700Sdhc: boot SDAM2[68..6f]: %s\n", gSd.sdamBuf);
}

// ---------------------------------------------------------------------------
// GPIO 55 Card Detect (live.dts: cd-gpios = <&tlmm 55 GPIO_ACTIVE_HIGH(0)>, bias-pull-up)
// 1 = card inserted (NC switch opens -> pulled high), 0 = empty (shorted to GND)
// ---------------------------------------------------------------------------
static bool readCardDetectRaw(uint32_t* ioOut = nullptr) {
    uint32_t io = rd32(gSd.tlmmCdBase, kTlmmGpioInOut);
    gSd.cdIoLast = io;
    if (ioOut) *ioOut = io;
    return (io & 1u) != 0u;
}

// ---------------------------------------------------------------------------
// GCC SDCC2 Reset & Clock Control
// ---------------------------------------------------------------------------
static bool gccSetAppsClock(const RcgConfig& cfg) {
    uint32_t cmd = rd32(gSd.gccBase, kGccSdcc2CmdRcgr);
    wr32(gSd.gccBase, kGccSdcc2CmdRcgr, cmd | kRcgCmdRootEn);
    const uint32_t mode = (cfg.cfg >> 12) & 3u;
    if (mode == 2u) {
        wr32(gSd.gccBase, kGccSdcc2M, cfg.m);
        wr32(gSd.gccBase, kGccSdcc2N, cfg.n);
        wr32(gSd.gccBase, kGccSdcc2D, cfg.d);
    }
    wr32(gSd.gccBase, kGccSdcc2CfgRcgr, cfg.cfg);
    wr32(gSd.gccBase, kGccSdcc2CmdRcgr, cmd | kRcgCmdRootEn | kRcgCmdUpdate);
    bool ok = false;
    for (int i = 0; i < 1000; ++i) {
        if ((rd32(gSd.gccBase, kGccSdcc2CmdRcgr) & kRcgCmdUpdate) == 0) {
            gSd.busClockHz = cfg.hz;
            ok = true;
            break;
        }
        IODelay(10);
    }
    wr32(gSd.gccBase, kGccSdcc2CmdRcgr, rd32(gSd.gccBase, kGccSdcc2CmdRcgr) & ~kRcgCmdRootEn);
    if (!ok) {
        gSd.lastStep = "gcc_rcg";
        gSd.lastErr = rd32(gSd.gccBase, kGccSdcc2CmdRcgr);
        IOLog("Y700Sdhc: GCC RCG update timeout for %u Hz (cmd=0x%x)\n", cfg.hz, gSd.lastErr);
    }
    return ok;
}

static bool gccWaitCbcr(uint32_t off, const char* name) {
    uint32_t v = rd32(gSd.gccBase, off);
    wr32(gSd.gccBase, off, v | kCbcrEnable);
    for (int i = 0; i < 1000; ++i) {
        if ((rd32(gSd.gccBase, off) & kCbcrClkOff) == 0) return true;
        IODelay(10);
    }
    IOLog("Y700Sdhc: GCC %s CBCR stayed off (0x%x)\n", name, rd32(gSd.gccBase, off));
    return false;
}

static bool gccResetAndEnableClocks() {
    // 1. Assert & deassert GCC_SDCC2_BCR
    wr32(gSd.gccBase, kGccSdcc2Bcr, 1);
    IODelay(100);
    wr32(gSd.gccBase, kGccSdcc2Bcr, 0);
    IODelay(100);

    // 2. Enable AHB interface clock first so SDHCI MMIO is live
    if (!gccWaitCbcr(kGccSdcc2AhbCbcr, "AHB")) return false;

    // 3. Configure APPS RCG to 400 kHz and enable APPS core clock
    if (!gccSetAppsClock(kClk400kHz)) return false;
    if (!gccWaitCbcr(kGccSdcc2AppsCbcr, "APPS")) return false;
    gSd.clocksOn = true;
    return true;
}

static void gccDisableClocks() {
    if (!gSd.gccBase) return;
    uint32_t apps = rd32(gSd.gccBase, kGccSdcc2AppsCbcr);
    wr32(gSd.gccBase, kGccSdcc2AppsCbcr, apps & ~kCbcrEnable);
    uint32_t ahb = rd32(gSd.gccBase, kGccSdcc2AhbCbcr);
    wr32(gSd.gccBase, kGccSdcc2AhbCbcr, ahb & ~kCbcrEnable);
    gSd.clocksOn = false;
}

// ---------------------------------------------------------------------------
// Qualcomm SDHCI-MSM v5 PWRCTL Handshake & Controller Helpers
// ---------------------------------------------------------------------------
static uint32_t handlePwrCtl(bool waitForEvent) {
    uint32_t st = rd32(gSd.sdhciBase, kMsmPwrctlStatus) & kMsmPwrIntMask;
    if (waitForEvent && st == 0) {
        for (int i = 0; i < 2000; ++i) {
            st = rd32(gSd.sdhciBase, kMsmPwrctlStatus) & kMsmPwrIntMask;
            if (st != 0) break;
            IODelay(10);
        }
    }
    if (st == 0) return 0;

    // Retry clear up to 50 times (sdhci-msm.c hardware quirk)
    for (int i = 0; i < 50; ++i) {
        wr32(gSd.sdhciBase, kMsmPwrctlClear, st);
        if ((rd32(gSd.sdhciBase, kMsmPwrctlStatus) & st) == 0) break;
        IODelay(10);
    }

    uint32_t ack = 0;
    if (st & (kMsmPwrBusOn | kMsmPwrBusOff)) ack |= kMsmPwrBusSuccess;
    if (st & (kMsmPwrIoHigh | kMsmPwrIoLow)) ack |= kMsmPwrIoSuccess;
    if (ack) {
        wr32(gSd.sdhciBase, kMsmPwrctlCtl, ack);
    }

    // Keep IO pad switch at 3.0V (SWITCH_EN=1, SWITCH=0)
    uint32_t vs = rd32(gSd.sdhciBase, kMsmVendorSpec);
    vs |= kMsmIoPadPwrSwEn;
    vs &= ~kMsmIoPadPwrSw;
    wr32(gSd.sdhciBase, kMsmVendorSpec, vs);
    return st;
}

static bool sdhciReset(uint8_t mask) {
    wr8(gSd.sdhciBase, kRegSoftwareReset, mask);
    for (int i = 0; i < 2000; ++i) {
        handlePwrCtl(false);
        if ((rd8(gSd.sdhciBase, kRegSoftwareReset) & mask) == 0) {
            if (mask & kResetAll) {
                handlePwrCtl(false);
            }
            return true;
        }
        IODelay(50);
    }
    IOLog("Y700Sdhc: SW reset 0x%x timeout (reg=0x%x)\n", mask, rd8(gSd.sdhciBase, kRegSoftwareReset));
    return false;
}

static bool sdhciSetBusClock(const RcgConfig& cfg) {
    wr16(gSd.sdhciBase, kRegClockControl, 0);
    IODelay(50);
    if (!gccSetAppsClock(cfg)) return false;

    // MSM SDHCI does not use internal divider; only enable INT_EN then CARD_EN.
    wr16(gSd.sdhciBase, kRegClockControl, kClkIntEn);
    bool stable = false;
    for (int i = 0; i < 2000; ++i) {
        if (rd16(gSd.sdhciBase, kRegClockControl) & kClkIntStable) {
            stable = true;
            break;
        }
        IODelay(10);
    }
    if (!stable) {
        IOLog("Y700Sdhc: SDHCI internal clock not stable (clk=0x%x)\n",
              rd16(gSd.sdhciBase, kRegClockControl));
        return false;
    }
    wr16(gSd.sdhciBase, kRegClockControl, static_cast<uint16_t>(kClkIntEn | kClkCardEn));
    IODelay(200);
    return true;
}

static bool sdhciInitHost() {
    // 1. Vendor POR + MSM v5 defaults (mirrors sdhci_msm_probe)
    wr32(gSd.sdhciBase, kMsmVendorSpec, kMsmVendorPorVal);
    uint32_t vs = rd32(gSd.sdhciBase, kMsmVendorSpec);
    vs &= ~(kMsmClkPwrsave | kMsmHcMclkSelMask | kMsmHcSelectInEn | kMsmHcSelectInMask | kMsmIoPadPwrSw);
    vs |= (kMsmHcMclkSelDflt | kMsmIoPadPwrSwEn);
    wr32(gSd.sdhciBase, kMsmVendorSpec, vs);

    uint32_t vs3 = rd32(gSd.sdhciBase, kMsmVendorSpec3);
    vs3 &= ~kMsmPwrsaveDll;
    wr32(gSd.sdhciBase, kMsmVendorSpec3, vs3);

    uint32_t caps = rd32(gSd.sdhciBase, kRegCapabilities);
    wr32(gSd.sdhciBase, kMsmVendorCaps0, caps | kMsmCanVdd300);

    // Mask GIC PWRCTL IRQ (we poll synchronously) and drain any POR PWRCTL event.
    wr32(gSd.sdhciBase, kMsmPwrctlMask, 0);
    handlePwrCtl(false);

    // 2. Full SDHCI reset
    if (!sdhciReset(kResetAll)) return false;

    // Re-apply vendor spec bits after SW reset
    vs = rd32(gSd.sdhciBase, kMsmVendorSpec);
    vs &= ~(kMsmClkPwrsave | kMsmHcMclkSelMask | kMsmHcSelectInEn | kMsmHcSelectInMask | kMsmIoPadPwrSw);
    vs |= (kMsmHcMclkSelDflt | kMsmIoPadPwrSwEn);
    wr32(gSd.sdhciBase, kMsmVendorSpec, vs);

    // 3. Configure polled status reporting (SIGNAL_ENABLE = 0 -> no unhandled GIC SPI 207)
    wr32(gSd.sdhciBase, kRegIntEnable, kIntStatusEnableAll);
    wr32(gSd.sdhciBase, kRegSignalEnable, 0);
    wr32(gSd.sdhciBase, kRegIntStatus, 0xffffffffu);
    wr8(gSd.sdhciBase, kRegTimeoutControl, 0x0e);
    wr8(gSd.sdhciBase, kRegHostControl, 0);
    wr16(gSd.sdhciBase, kRegHostControl2, 0);

    // 4. Enable 3.0V bus power and ACK PWRCTL BUS_ON
    wr8(gSd.sdhciBase, kRegPowerControl, static_cast<uint8_t>(kPwr300V | kPwrOn));
    uint32_t pwrSt = handlePwrCtl(true);
    gSd.hostVer = rd16(gSd.sdhciBase, kRegHostVersion);
    gSd.mciVer  = rd32(gSd.sdhciBase, kMsmCoreMciVersion);
    IOLog("Y700Sdhc: host ver=0x%04x mci=0x%08x caps=0x%08x pwrAck=0x%x\n",
          gSd.hostVer, gSd.mciVer, caps, pwrSt);

    // 5. Start 400 kHz identification clock and wait >= 74 SD clock cycles
    if (!sdhciSetBusClock(kClk400kHz)) return false;
    IOSleep(5);
    return true;
}

// ---------------------------------------------------------------------------
// SD Command & PIO Data Engine
// ---------------------------------------------------------------------------
static bool waitPresentClear(uint32_t mask, uint32_t timeoutMs) {
    const uint64_t deadline = nowMs() + timeoutMs;
    while (true) {
        if ((rd32(gSd.sdhciBase, kRegPresentState) & mask) == 0) return true;
        if (nowMs() >= deadline) return false;
        IODelay(10);
    }
}

static bool sendCmd(uint8_t cmdIdx, uint32_t arg, uint16_t flags, uint32_t resp[4], bool quiet = false) {
    const bool waitBusy = (flags & 0x03u) == kCmdRespShortBusy;
    const uint32_t inhibit = waitBusy ? (kPrsCmdInhibit | kPrsDataInhibit) : kPrsCmdInhibit;
    if (!waitPresentClear(inhibit, 500)) {
        if (!quiet) {
            IOLog("Y700Sdhc: CMD%u inhibit timeout (prs=0x%x)\n",
                  cmdIdx, rd32(gSd.sdhciBase, kRegPresentState));
        }
        sdhciReset(kResetCmd | kResetData);
        return false;
    }

    wr32(gSd.sdhciBase, kRegIntStatus, 0xffffffffu);
    wr32(gSd.sdhciBase, kRegArgument, arg);
    wr16(gSd.sdhciBase, kRegTransferMode, 0);
    const uint16_t cmdReg = static_cast<uint16_t>((static_cast<uint16_t>(cmdIdx) << 8) | (flags & 0xffu));
    wr16(gSd.sdhciBase, kRegCommand, cmdReg);

    const uint64_t deadline = nowMs() + 500;
    uint32_t st = 0;
    while (true) {
        st = rd32(gSd.sdhciBase, kRegIntStatus);
        if (st & (kIntResponse | kIntErrorMask)) break;
        if (nowMs() >= deadline) {
            if (!quiet) IOLog("Y700Sdhc: CMD%u timeout (st=0x%x prs=0x%x)\n",
                              cmdIdx, st, rd32(gSd.sdhciBase, kRegPresentState));
            sdhciReset(kResetCmd);
            return false;
        }
        IODelay(5);
    }

    if (st & kIntErrorMask) {
        if (!quiet) IOLog("Y700Sdhc: CMD%u error st=0x%x\n", cmdIdx, st);
        wr32(gSd.sdhciBase, kRegIntStatus, st);
        sdhciReset(kResetCmd | kResetData);
        return false;
    }
    wr32(gSd.sdhciBase, kRegIntStatus, kIntResponse);

    if (resp) {
        resp[0] = rd32(gSd.sdhciBase, kRegResponse0 + 0);
        resp[1] = rd32(gSd.sdhciBase, kRegResponse0 + 4);
        resp[2] = rd32(gSd.sdhciBase, kRegResponse0 + 8);
        resp[3] = rd32(gSd.sdhciBase, kRegResponse0 + 12);
    }

    if (waitBusy) {
        const uint64_t busyDeadline = nowMs() + 2000;
        while (true) {
            st = rd32(gSd.sdhciBase, kRegIntStatus);
            if (st & kIntErrorMask) {
                if (!quiet) IOLog("Y700Sdhc: CMD%u busy err st=0x%x\n", cmdIdx, st);
                wr32(gSd.sdhciBase, kRegIntStatus, st);
                sdhciReset(kResetCmd | kResetData);
                return false;
            }
            if (st & kIntDataEnd) {
                wr32(gSd.sdhciBase, kRegIntStatus, kIntDataEnd);
                break;
            }
            if (nowMs() >= busyDeadline) {
                if (!quiet) IOLog("Y700Sdhc: CMD%u busy timeout (st=0x%x)\n", cmdIdx, st);
                sdhciReset(kResetCmd | kResetData);
                return false;
            }
            IODelay(10);
        }
    }
    return true;
}

static bool sendAppCmd(uint8_t acmdIdx, uint32_t arg, uint16_t flags, uint32_t rca, uint32_t resp[4], bool quiet = false) {
    uint32_t r55[4] = {};
    if (!sendCmd(55, rca, kCmdRespShort | kCmdCrc | kCmdIndex, r55, quiet)) return false;
    return sendCmd(acmdIdx, arg, flags, resp, quiet);
}

static bool pioTransfer(uint8_t cmdIdx, uint32_t arg, bool isRead, uint16_t blkSize, uint16_t blkCount, uint8_t* buf) {
    if (!waitPresentClear(kPrsCmdInhibit | kPrsDataInhibit, 1000)) {
        IOLog("Y700Sdhc: CMD%u data inhibit timeout (prs=0x%x)\n",
              cmdIdx, rd32(gSd.sdhciBase, kRegPresentState));
        sdhciReset(kResetCmd | kResetData);
        return false;
    }

    wr32(gSd.sdhciBase, kRegIntStatus, 0xffffffffu);
    wr16(gSd.sdhciBase, kRegBlockSize, blkSize);
    wr16(gSd.sdhciBase, kRegBlockCount, blkCount);
    wr32(gSd.sdhciBase, kRegArgument, arg);

    uint16_t xfer = 0;
    if (isRead) xfer |= kXferRead;
    if (blkCount > 1) xfer |= (kXferMulti | kXferBlkCntEn);
    wr16(gSd.sdhciBase, kRegTransferMode, xfer);

    const uint16_t cmdReg = static_cast<uint16_t>(
        (static_cast<uint16_t>(cmdIdx) << 8) | kCmdRespShort | kCmdCrc | kCmdIndex | kCmdData);
    wr16(gSd.sdhciBase, kRegCommand, cmdReg);

    // Wait for command response
    const uint64_t cmdDeadline = nowMs() + 500;
    uint32_t st = 0;
    while (true) {
        st = rd32(gSd.sdhciBase, kRegIntStatus);
        if (st & (kIntResponse | kIntErrorMask)) break;
        if (nowMs() >= cmdDeadline) {
            IOLog("Y700Sdhc: CMD%u data resp timeout (st=0x%x)\n", cmdIdx, st);
            sdhciReset(kResetCmd | kResetData);
            return false;
        }
        IODelay(2);
    }
    if (st & kIntErrorMask) {
        IOLog("Y700Sdhc: CMD%u data resp err st=0x%x\n", cmdIdx, st);
        wr32(gSd.sdhciBase, kRegIntStatus, st);
        sdhciReset(kResetCmd | kResetData);
        return false;
    }
    wr32(gSd.sdhciBase, kRegIntStatus, kIntResponse);

    // PIO block loop
    const uint32_t wordsPerBlock = blkSize / 4u;
    const uint32_t readyInt = isRead ? kIntDataAvail : kIntSpaceAvail;
    const uint32_t readyPrs = isRead ? kPrsDataAvail : kPrsSpaceAvail;
    volatile uint32_t* fifo = reinterpret_cast<volatile uint32_t*>(gSd.sdhciBase + kRegBuffer);

    for (uint16_t b = 0; b < blkCount; ++b) {
        const uint64_t blkDeadline = nowMs() + 1500;
        while (true) {
            st = rd32(gSd.sdhciBase, kRegIntStatus);
            if (st & kIntErrorMask) {
                IOLog("Y700Sdhc: CMD%u blk %u/%u err st=0x%x\n", cmdIdx, b, blkCount, st);
                wr32(gSd.sdhciBase, kRegIntStatus, st);
                sdhciReset(kResetCmd | kResetData);
                if (blkCount > 1) sendCmd(12, 0, kCmdRespShortBusy | kCmdCrc | kCmdIndex | kCmdAbort, nullptr, true);
                return false;
            }
            if ((st & readyInt) || (rd32(gSd.sdhciBase, kRegPresentState) & readyPrs)) {
                wr32(gSd.sdhciBase, kRegIntStatus, readyInt);
                break;
            }
            if (nowMs() >= blkDeadline) {
                IOLog("Y700Sdhc: CMD%u blk %u/%u PIO timeout (st=0x%x prs=0x%x)\n",
                      cmdIdx, b, blkCount, st, rd32(gSd.sdhciBase, kRegPresentState));
                sdhciReset(kResetCmd | kResetData);
                if (blkCount > 1) sendCmd(12, 0, kCmdRespShortBusy | kCmdCrc | kCmdIndex | kCmdAbort, nullptr, true);
                return false;
            }
            IODelay(2);
        }

        uint8_t* dst = buf + static_cast<size_t>(b) * blkSize;
        if (isRead) {
            for (uint32_t w = 0; w < wordsPerBlock; ++w) {
                uint32_t v = *fifo;
                dst[w * 4 + 0] = static_cast<uint8_t>(v & 0xffu);
                dst[w * 4 + 1] = static_cast<uint8_t>((v >> 8) & 0xffu);
                dst[w * 4 + 2] = static_cast<uint8_t>((v >> 16) & 0xffu);
                dst[w * 4 + 3] = static_cast<uint8_t>((v >> 24) & 0xffu);
            }
        } else {
            for (uint32_t w = 0; w < wordsPerBlock; ++w) {
                uint32_t v = static_cast<uint32_t>(dst[w * 4 + 0]) |
                             (static_cast<uint32_t>(dst[w * 4 + 1]) << 8) |
                             (static_cast<uint32_t>(dst[w * 4 + 2]) << 16) |
                             (static_cast<uint32_t>(dst[w * 4 + 3]) << 24);
                *fifo = v;
            }
        }
        __asm__ volatile("dsb sy" ::: "memory");
    }

    // Wait for TRANSFER_COMPLETE (DATA_END)
    const uint64_t endDeadline = nowMs() + 2500;
    while (true) {
        st = rd32(gSd.sdhciBase, kRegIntStatus);
        if (st & kIntErrorMask) {
            IOLog("Y700Sdhc: CMD%u end err st=0x%x\n", cmdIdx, st);
            wr32(gSd.sdhciBase, kRegIntStatus, st);
            sdhciReset(kResetCmd | kResetData);
            if (blkCount > 1) sendCmd(12, 0, kCmdRespShortBusy | kCmdCrc | kCmdIndex | kCmdAbort, nullptr, true);
            return false;
        }
        if (st & kIntDataEnd) {
            wr32(gSd.sdhciBase, kRegIntStatus, kIntDataEnd);
            break;
        }
        if (nowMs() >= endDeadline) {
            IOLog("Y700Sdhc: CMD%u DATA_END timeout (st=0x%x)\n", cmdIdx, st);
            sdhciReset(kResetCmd | kResetData);
            if (blkCount > 1) sendCmd(12, 0, kCmdRespShortBusy | kCmdCrc | kCmdIndex | kCmdAbort, nullptr, true);
            return false;
        }
        IODelay(5);
    }

    if (blkCount > 1) {
        if (!sendCmd(12, 0, kCmdRespShortBusy | kCmdCrc | kCmdIndex | kCmdAbort, nullptr)) {
            return false;
        }
    }

    // For writes, wait for card internal programming to return to TRAN state (CMD13).
    if (!isRead) {
        const uint64_t wrDeadline = nowMs() + 3000;
        while (true) {
            uint32_t r13[4] = {};
            if (!sendCmd(13, gSd.rca, kCmdRespShort | kCmdCrc | kCmdIndex, r13)) return false;
            const uint32_t state = (r13[0] >> 9) & 0xfu;
            const bool ready = (r13[0] & (1u << 8)) != 0;
            if (ready && state == 4u) break; // TRAN
            if (nowMs() >= wrDeadline) {
                IOLog("Y700Sdhc: write CMD13 ready timeout (r13=0x%x)\n", r13[0]);
                return false;
            }
            IODelay(50);
        }
    }

    return true;
}

static bool transferBlocksLocked(uint64_t lba, uint32_t count, bool isRead, uint8_t* buf) {
    if (count == 0 || count > kMaxChunkBlocks) return false;
    const uint32_t arg = gSd.sdhc ? static_cast<uint32_t>(lba) : static_cast<uint32_t>(lba << 9);
    const uint8_t cmdIdx = isRead ? (count > 1 ? 18 : 17) : (count > 1 ? 25 : 24);

    for (int attempt = 0; attempt < 3; ++attempt) {
        if (pioTransfer(cmdIdx, arg, isRead, kBlockSize, static_cast<uint16_t>(count), buf)) {
            return true;
        }
        IODelay(1000);
    }
    return false;
}

// ---------------------------------------------------------------------------
// SD Card Identification & Bring-Up (SDSC / SDHC / SDXC, 4-bit, 50/25 MHz)
// ---------------------------------------------------------------------------
static void buildProductString() {
    // Format "SD <PNM>" (e.g. "SD SC128") into gSd.productStr
    char* p = gSd.productStr;
    const char prefix[] = "Legion Y700 TF ";
    size_t i = 0;
    for (; prefix[i] != '\0'; ++i) p[i] = prefix[i];
    for (int k = 0; k < 5 && gSd.cidPnm[k] != '\0'; ++k) {
        if (gSd.cidPnm[k] != ' ') p[i++] = gSd.cidPnm[k];
    }
    p[i] = '\0';
}

static bool initCardLocked() {
    gSd.cardPresent  = false;
    gSd.sdhc         = false;
    gSd.highSpeed    = false;
    gSd.rca          = 0;
    gSd.totalSectors = 0;

    // Power cycle rails + reset GCC & SDHCI cleanly
    gSd.lastStep = "rails"; gSd.lastErr = 0;
    powerRailsOff();
    powerRailsOn();
    gSd.lastStep = "gcc";
    if (!gccResetAndEnableClocks()) return false;
    gSd.lastStep = "host";
    if (!sdhciInitHost()) return false;

    // CMD0: GO_IDLE_STATE
    gSd.lastStep = "cmd0";
    if (!sendCmd(0, 0, kCmdRespNone, nullptr)) return false;
    IOSleep(2);

    // CMD8: SEND_IF_COND (2.7-3.6V, check pattern 0xAA)
    gSd.lastStep = "cmd8";
    uint32_t r8[4] = {};
    bool v2 = false;
    if (sendCmd(8, 0x000001aau, kCmdRespShort | kCmdCrc | kCmdIndex, r8, true)) {
        if ((r8[0] & 0xfffu) == 0x1aau) {
            v2 = true;
        }
    }

    // ACMD41: SD_SEND_OP_COND (3.3V window, HCS=1 if v2, S18R=0 to stay at 3.3V)
    gSd.lastStep = "acmd41";
    const uint32_t ocrArg = v2 ? 0x40ff8000u : 0x00ff8000u;
    uint32_t ocr = 0;
    const uint64_t ocrDeadline = nowMs() + 1500;
    while (true) {
        uint32_t r41[4] = {};
        if (!sendAppCmd(41, ocrArg, kCmdRespShort, 0, r41, true)) {
            if (nowMs() >= ocrDeadline) {
                gSd.lastErr = rd32(gSd.sdhciBase, kRegPresentState);
                IOLog("Y700Sdhc: ACMD41 no response (card absent or unsupported)\n");
                return false;
            }
            IOSleep(10);
            continue;
        }
        ocr = r41[0];
        if (ocr & (1u << 31)) break;
        if (nowMs() >= ocrDeadline) {
            gSd.lastErr = ocr;
            IOLog("Y700Sdhc: ACMD41 ready timeout (ocr=0x%x)\n", ocr);
            return false;
        }
        IOSleep(10);
    }
    gSd.sdhc = (ocr & (1u << 30)) != 0;

    // CMD2: ALL_SEND_CID
    gSd.lastStep = "cmd2";
    uint32_t cid[4] = {};
    if (!sendCmd(2, 0, kCmdRespLong | kCmdCrc, cid)) return false;
    decodeCidProduct(cid, &gSd.cidMid, gSd.cidPnm);

    // CMD3: SEND_RELATIVE_ADDR
    gSd.lastStep = "cmd3";
    uint32_t r3[4] = {};
    if (!sendCmd(3, 0, kCmdRespShort | kCmdCrc | kCmdIndex, r3)) return false;
    gSd.rca = r3[0] & 0xffff0000u;

    // CMD9: SEND_CSD
    gSd.lastStep = "cmd9";
    uint32_t csd[4] = {};
    if (!sendCmd(9, gSd.rca, kCmdRespLong | kCmdCrc, csd)) return false;
    int csdVer = decodeCsdSectors(csd, &gSd.totalSectors);
    if (csdVer < 0 || gSd.totalSectors == 0) {
        gSd.lastErr = csd[3];
        IOLog("Y700Sdhc: invalid CSD (ver=%d raw=%08x %08x %08x %08x)\n",
              csdVer, csd[3], csd[2], csd[1], csd[0]);
        return false;
    }

    // CMD7: SELECT_CARD
    gSd.lastStep = "cmd7";
    uint32_t r7[4] = {};
    if (!sendCmd(7, gSd.rca, kCmdRespShortBusy | kCmdCrc | kCmdIndex, r7)) return false;

    // CMD16: SET_BLOCKLEN = 512 (required for SDSC, harmless for SDHC)
    if (!gSd.sdhc) {
        gSd.lastStep = "cmd16";
        if (!sendCmd(16, kBlockSize, kCmdRespShort | kCmdCrc | kCmdIndex, nullptr)) return false;
    }

    // Bump clock to 25 MHz Default Speed for data commands
    gSd.lastStep = "clk25";
    if (!sdhciSetBusClock(kClk25MHz)) return false;

    // Read SCR via ACMD51 (8 bytes) to check 4-bit & SD spec version
    uint8_t scr[8] = {};
    uint32_t r55[4] = {};
    bool hasScr = false;
    if (sendCmd(55, gSd.rca, kCmdRespShort | kCmdCrc | kCmdIndex, r55) &&
        pioTransfer(51, 0, true, 8, 1, scr)) {
        hasScr = true;
    }
    const uint8_t sdSpec = hasScr ? (scr[0] & 0x0fu) : 0;
    const uint8_t busWidths = hasScr ? (scr[1] & 0x0fu) : 0x05;

    // Switch to 4-bit bus width if supported
    bool fourBit = false;
    if (busWidths & 0x04u) {
        if (sendAppCmd(6, 2u, kCmdRespShort | kCmdCrc | kCmdIndex, gSd.rca, nullptr)) {
            uint8_t hc = rd8(gSd.sdhciBase, kRegHostControl);
            wr8(gSd.sdhciBase, kRegHostControl, static_cast<uint8_t>(hc | kHostCtrl4Bit));
            fourBit = true;
        }
    }

    // Try High-Speed 50 MHz (CMD6) if SD Spec >= 1.10, with automatic self-verified 25 MHz fallback
    bool hsOk = false;
    if (sdSpec >= 1) {
        uint8_t sw[64] = {};
        if (pioTransfer(6, 0x00fffff1u, true, 64, 1, sw) && (sw[13] & 0x02u)) {
            if (pioTransfer(6, 0x80fffff1u, true, 64, 1, sw) && ((sw[16] & 0x0fu) == 1u)) {
                uint8_t hc = rd8(gSd.sdhciBase, kRegHostControl);
                wr8(gSd.sdhciBase, kRegHostControl, static_cast<uint8_t>(hc | kHostCtrlHiSpd));
                if (sdhciSetBusClock(kClk50MHz)) {
                    // Self-verify sector 0 read at 50 MHz!
                    if (transferBlocksLocked(0, 1, true, gIoBuf)) {
                        hsOk = true;
                    } else {
                        IOLog("Y700Sdhc: 50 MHz verify failed, falling back to 25 MHz\n");
                        hc = rd8(gSd.sdhciBase, kRegHostControl);
                        wr8(gSd.sdhciBase, kRegHostControl, static_cast<uint8_t>(hc & ~kHostCtrlHiSpd));
                        sdhciSetBusClock(kClk25MHz);
                    }
                }
            }
        }
    }

    // Final sector 0 verification read if not already done at 50 MHz
    if (!hsOk) {
        gSd.lastStep = "read0";
        if (!transferBlocksLocked(0, 1, true, gIoBuf)) {
            IOLog("Y700Sdhc: sector 0 verify read failed\n");
            return false;
        }
    }

    const uint16_t sig = static_cast<uint16_t>(gIoBuf[510]) | (static_cast<uint16_t>(gIoBuf[511]) << 8);
    gSd.mbrSig      = sig;
    gSd.busBits     = fourBit ? 4u : 1u;
    gSd.highSpeed   = hsOk;
    gSd.cardPresent = true;
    gSd.lastStep    = "ok";
    gSd.lastErr     = 0;
    buildProductString();

    const uint64_t mib = (gSd.totalSectors * 512ULL) / (1024ULL * 1024ULL);
    IOLog("Y700Sdhc: READY mid=0x%02x pnm=%s %s csd=v%d sectors=%llu (%llu MiB) %u-bit %u MHz mbrSig=0x%04x\n",
          gSd.cidMid, gSd.cidPnm, gSd.sdhc ? "SDHC/XC" : "SDSC",
          csdVer + 1, gSd.totalSectors, mib,
          fourBit ? 4u : 1u, gSd.busClockHz / 1000000u, sig);
    return true;
}

static void quiesceHwForSleepLocked() {
    if (!gSd.hwMapped || gSd.hwQuiesced) return;
    if (gSd.clocksOn) {
        wr16(gSd.sdhciBase, kRegClockControl, 0);
        wr8(gSd.sdhciBase, kRegPowerControl, 0);
        handlePwrCtl(false);
    }
    gccDisableClocks();
    powerRailsOff();
    gSd.hwQuiesced = true;
}

static void powerDownCardLocked() {
    if (gSd.hwMapped) {
        if (gSd.clocksOn) {
            wr16(gSd.sdhciBase, kRegClockControl, 0);
            wr8(gSd.sdhciBase, kRegPowerControl, 0);
            handlePwrCtl(false);
        }
        gccDisableClocks();
        powerRailsOff();
    }
    gSd.hwQuiesced   = false;
    gSd.cardPresent  = false;
    gSd.highSpeed    = false;
    gSd.rca          = 0;
    gSd.totalSectors = 0;
    gSd.busClockHz   = 0;
}

static void onSystemPowerState(bool wake) {
    if (!gSd.lock || !gSd.hwMapped) return;
    if (!wake) {
        __atomic_store_n(&gSd.suspending, 1u, __ATOMIC_RELEASE);
        IOLockLock(gSd.lock);
        if (!gSd.suspended) {
            gSd.suspended = true;
            gSd.wasPresentBeforeSleep = gSd.cardPresent;
            quiesceHwForSleepLocked();
            IOLog("Y700Sdhc: suspend (wasPresent=%d)\n", gSd.wasPresentBeforeSleep ? 1 : 0);
        }
        IOLockUnlock(gSd.lock);
        return;
    }

    bool notifyOffline = false;
    IOLockLock(gSd.lock);
    if (gSd.suspended) {
        // Restore GPIO 55 CD pin config after SoC sleep before checking card presence
        wr32(gSd.tlmmCdBase, kTlmmGpioCfg, kTlmmCdCfgInputPu);
        IODelay(200);
        if (gSd.wasPresentBeforeSleep) {
            if (readCardDetectRaw()) {
                gSd.hwQuiesced = false;
                bool ok = initCardLocked();
                if (!ok) {
                    IOSleep(30);
                    ok = initCardLocked();
                }
                if (ok) {
                    IOLog("Y700Sdhc: resume ok (sec=%llu %u-bit %u MHz)\n",
                          gSd.totalSectors, gSd.busBits, gSd.busClockHz / 1000000u);
                } else {
                    IOLog("Y700Sdhc: resume re-init failed (step=%s err=0x%x)\n",
                          gSd.lastStep, gSd.lastErr);
                    powerDownCardLocked();
                    notifyOffline = true;
                }
            } else {
                IOLog("Y700Sdhc: card removed during sleep\n");
                powerDownCardLocked();
                notifyOffline = true;
            }
        }
        gSd.hwQuiesced = false;
        gSd.suspended  = false;
        __atomic_store_n(&gSd.suspending, 0u, __ATOMIC_RELEASE);
    }
    IOLockUnlock(gSd.lock);

    if (notifyOffline && gSd.disk) {
        publishDiagProperty();
        ioSvcMessageClients(gSd.disk, kIOMessageMediaStateHasChanged,
                            reinterpret_cast<void*>(kIOMediaStateOffline), 0);
    }
}

// ---------------------------------------------------------------------------
// IOKit Block Storage Device Registration & Hotplug Thread
// ---------------------------------------------------------------------------
static bool createAndRegisterDisk(void* provider) {
    void* disk = nativeProjectDiskAlloc(&gNativeProjectDiskMeta);
    if (!disk) {
        IOLog("Y700Sdhc: NativeProjectDisk alloc failed\n");
        return false;
    }
    if (!ioBlockDevInit(disk, nullptr)) {
        IOLog("Y700Sdhc: IOBlockStorageDevice::init failed\n");
        osObjRelease(disk);
        return false;
    }

    // Mark as External Secure Digital so macOS treats it as a removable TF/SD card.
    ioRegSetName(disk, "Y700Sdhc", nullptr);
    void* proto = osDictWithCapacity(2);
    if (proto) {
        void* type = osStringWithCString("Secure Digital");
        void* loc  = osStringWithCString("External");
        if (type) {
            osDictSetObject(proto, "Physical Interconnect", type);
            osObjRelease(type);
        }
        if (loc) {
            osDictSetObject(proto, "Physical Interconnect Location", loc);
            osObjRelease(loc);
        }
        ioRegSetPropertyObj(disk, "Protocol Characteristics", proto);
        osObjRelease(proto);
    }

    // Keep disk pointer BEFORE attach/start/registerService so all vtable hooks recognize gSd.disk!
    gSd.disk = disk;

    void* parent = ioSvcGetProvider(provider);
    if (!parent) parent = provider;

    if (!ioSvcAttach(disk, parent)) {
        IOLog("Y700Sdhc: IOService::attach failed\n");
        gSd.disk = nullptr;
        osObjRelease(disk);
        return false;
    }
    if (!ioSvcStart(disk, parent)) {
        IOLog("Y700Sdhc: IOService::start failed\n");
        gSd.disk = nullptr;
        osObjRelease(disk);
        return false;
    }
    ioSvcRegisterService(disk, 0);
    publishDiagProperty();
    IOLog("Y700Sdhc: registered IOBlockStorageDevice (present=%d)\n", gSd.cardPresent ? 1 : 0);
    return true;
}

static void sdhcWorkerThread(void* arg, int /*waitResult*/) {
    gSd.provider = arg;
    IOSleep(1500);
    IOLog("Y700Sdhc: worker starting\n");
    captureBootSdamSleepForensics();

    gSd.lock = IOLockAlloc();
    if (!gSd.lock) {
        IOLog("Y700Sdhc: IOLockAlloc failed\n");
        return;
    }

    // 1. Lookup ldob9 / ldob8 RPMh addresses from cmd-db
    if (!lookupRegulators()) {
        IOLog("Y700Sdhc: regulator lookup failed, aborting\n");
        return;
    }

    // 2. Map GCC SDCC2, TLMM SDC2, TLMM GPIO 55 (CD), and SDHCI-MSM v5 MMIO
    gSd.gccBase       = mapPhys(kGccSdcc2Phys, kGccSdcc2Size);
    gSd.tlmmSdcc2Base = mapPhys(kTlmmSdcc2Phys, kTlmmPageSize);
    gSd.tlmmCdBase    = mapPhys(kTlmmCdGpioPhys, kTlmmPageSize);
    gSd.sdhciBase     = mapPhys(kSdhciPhys, kSdhciSize);
    if (!gSd.gccBase || !gSd.tlmmSdcc2Base || !gSd.tlmmCdBase || !gSd.sdhciBase) {
        IOLog("Y700Sdhc: MMIO map failed (gcc=%p tlmm=%p cd=%p hc=%p)\n",
              (void*)gSd.gccBase, (void*)gSd.tlmmSdcc2Base,
              (void*)gSd.tlmmCdBase, (void*)gSd.sdhciBase);
        return;
    }
    gSd.hwMapped = true;

    // Configure GPIO 55 as input with pull-up for card detect
    wr32(gSd.tlmmCdBase, kTlmmGpioCfg, kTlmmCdCfgInputPu);
    IOSleep(2);

    uint32_t cdIo = 0;
    const bool cdPresent = readCardDetectRaw(&cdIo);
    IOLog("Y700Sdhc: GPIO55 CD io=0x%x present=%d\n", cdIo, cdPresent ? 1 : 0);

    // 3. Initial probe on boot (if CD says present, try up to 2 times)
    IOLockLock(gSd.lock);
    if (cdPresent) {
        if (!initCardLocked()) {
            IOSleep(50);
            if (!initCardLocked()) {
                powerDownCardLocked();
            }
        }
    }
    IOLockUnlock(gSd.lock);

    // 4. Publish IOBlockStorageDevice so IOBlockStorageDriver + IOMedia attach
    if (!createAndRegisterDisk(arg)) {
        return;
    }

    // 5. Hotplug monitor loop (500 ms cadence)
    while (true) {
        IOSleep(500);
        if (__atomic_load_n(&gSd.suspending, __ATOMIC_ACQUIRE) != 0u) {
            continue;
        }
        const bool cd = readCardDetectRaw();

        if (!cd) {
            bool notifyOffline = false;
            IOLockLock(gSd.lock);
            if (!gSd.suspended) {
                gSd.userEjected = false;
                if (gSd.cardPresent) {
                    IOLog("Y700Sdhc: card physically removed\n");
                    powerDownCardLocked();
                    notifyOffline = true;
                }
            }
            IOLockUnlock(gSd.lock);
            if (notifyOffline && gSd.disk) {
                publishDiagProperty();
                ioSvcMessageClients(gSd.disk, kIOMessageMediaStateHasChanged,
                                    reinterpret_cast<void*>(kIOMediaStateOffline), 0);
            }
        } else if (!gSd.cardPresent && !gSd.userEjected) {
            // Debounce insertion
            IOSleep(150);
            if (__atomic_load_n(&gSd.suspending, __ATOMIC_ACQUIRE) != 0u || !readCardDetectRaw()) continue;

            bool notifyOnline = false;
            IOLockLock(gSd.lock);
            if (!gSd.suspended && !gSd.cardPresent && !gSd.userEjected) {
                IOLog("Y700Sdhc: card inserted, initializing...\n");
                if (initCardLocked()) {
                    notifyOnline = true;
                } else {
                    powerDownCardLocked();
                }
            }
            IOLockUnlock(gSd.lock);

            publishDiagProperty();
            if (notifyOnline && gSd.disk) {
                ioSvcMessageClients(gSd.disk, kIOMessageMediaStateHasChanged,
                                    reinterpret_cast<void*>(kIOMediaStateOnline), 0);
            } else {
                // Back off slightly on failed card init to avoid hammering rails
                IOSleep(1500);
            }
        }
    }
}

static inline bool isSdDisk(const void* self) {
    return self != nullptr && self == gSd.disk;
}

} // namespace

// ---------------------------------------------------------------------------
// Exported Hooks Called from Patched NativeRamBlock.o
// ---------------------------------------------------------------------------
extern "C" {

void y700_sd_after_join_power(void* ramBlock) {
    nativeRamBlockJoinPower(ramBlock);
    if (__sync_bool_compare_and_swap(&gStarted, 0, 1)) {
        void* thread = nullptr;
        if (kernel_thread_start(signThreadContinue(sdhcWorkerThread), ramBlock, &thread) == 0 && thread) {
            thread_set_thread_name(thread, "y700-sdhc");
            thread_deallocate(thread);
        } else {
            IOLog("Y700Sdhc: kernel_thread_start failed\n");
        }
    }
}

void y700_sd_unlock_after_off(void* mtx) {
    lck_mtx_unlock(mtx);
    onSystemPowerState(false);
}

void y700_sd_unlock_after_on(void* mtx) {
    lck_mtx_unlock(mtx);
    onSystemPowerState(true);
}

int32_t y700_sd_doEjectMedia(void* self) {
    if (!isSdDisk(self)) return kIOReturnUnsupported;
    IOLog("Y700Sdhc: doEjectMedia\n");
    IOLockLock(gSd.lock);
    gSd.userEjected = true;
    powerDownCardLocked();
    IOLockUnlock(gSd.lock);
    return kIOReturnSuccess;
}

int32_t y700_sd_doSynchronizeCache(void* self) {
    (void)self;
    // All writes wait for CMD13 TRAN ready before completing, so cache is always clean.
    return kIOReturnSuccess;
}

const char* y700_sd_getVendorString(void* self) {
    return isSdDisk(self) ? "Lenovo" : "Native";
}

const char* y700_sd_getProductString(void* self) {
    return isSdDisk(self) ? gSd.productStr : "Project Image";
}

const char* y700_sd_getAdditionalDeviceInfoString(void* self) {
    return isSdDisk(self) ? "SM8750 SDCC2 TF" : "NativeProjectDisk";
}

int32_t y700_sd_reportEjectability(void* self, bool* isEjectable) {
    if (isEjectable) *isEjectable = isSdDisk(self);
    return kIOReturnSuccess;
}

int32_t y700_sd_reportRemovability(void* self, bool* isRemovable) {
    if (isRemovable) *isRemovable = isSdDisk(self);
    return kIOReturnSuccess;
}

int32_t y700_sd_reportWriteProtection(void* self, bool* isWriteProtected) {
    // Original NativeProjectDisk is read-only (true); microSD slot has no physical WP switch (false).
    if (isWriteProtected) *isWriteProtected = !isSdDisk(self);
    return kIOReturnSuccess;
}

int32_t y700_sd_reportMaxValidBlock(void* self, uint64_t* maxBlock) {
    if (!maxBlock) return kIOReturnBadArgument;
    if (isSdDisk(self)) {
        const uint64_t secs = gSd.totalSectors;
        *maxBlock = (secs > 0) ? (secs - 1ULL) : 0ULL;
        return kIOReturnSuccess;
    }
    // Original NativeProjectDisk::reportMaxValidBlock reads sizeBytes at [this + 0x98]
    const uint64_t sizeBytes = *reinterpret_cast<const uint64_t*>(
        reinterpret_cast<const uint8_t*>(self) + 0x98);
    *maxBlock = (sizeBytes >> 9) - 1ULL;
    return kIOReturnSuccess;
}

int32_t y700_sd_reportMediaState(void* self, bool* mediaPresent, bool* changedState) {
    if (isSdDisk(self)) {
        if (mediaPresent) *mediaPresent = gSd.cardPresent;
        if (changedState) *changedState = false;
        return kIOReturnSuccess;
    }
    if (mediaPresent) *mediaPresent = true;
    if (changedState) *changedState = false;
    return kIOReturnSuccess;
}

// Called from NativeProjectDisk::doAsyncReadWrite when [this + 0x98] == 0 (gSd.disk).
// Arguments buffer != nullptr, completion != nullptr, nblks > 0 already verified by caller.
int32_t y700_sd_doAsyncReadWrite(
    void* self,
    void* buffer,
    uint64_t block,
    uint64_t nblks,
    IOStorageAttributes* /*attrs*/,
    IOStorageCompletion* completion) {
    if (!isSdDisk(self)) {
        return kIOReturnBadArgument;
    }

    const uint64_t totalBytes = nblks * kBlockSize;
    if (ioMemDescGetLength(buffer) < totalBytes) {
        return kIOReturnBadArgument;
    }

    const uint32_t dir = ioMemDescGetDirection(buffer);
    if (dir != kIODirectionIn && dir != kIODirectionOut) {
        return kIOReturnBadArgument;
    }
    const bool isRead = (dir == kIODirectionIn);

    IOLockLock(gSd.lock);
    for (int wait = 0; (gSd.suspended || gSd.hwQuiesced) && wait < 500; ++wait) {
        IOLockUnlock(gSd.lock);
        IOSleep(10);
        IOLockLock(gSd.lock);
    }
    if (gSd.suspended || gSd.hwQuiesced || !gSd.clocksOn) {
        IOLockUnlock(gSd.lock);
        ioStorageComplete(completion, kIOReturnIOError, 0);
        return kIOReturnSuccess;
    }
    if (!gSd.cardPresent || gSd.totalSectors == 0) {
        IOLockUnlock(gSd.lock);
        ioStorageComplete(completion, kIOReturnNoMedia, 0);
        return kIOReturnSuccess;
    }
    if (block >= gSd.totalSectors || nblks > (gSd.totalSectors - block)) {
        IOLockUnlock(gSd.lock);
        ioStorageComplete(completion, kIOReturnBadArgument, 0);
        return kIOReturnSuccess;
    }

    uint64_t doneBytes = 0;
    int32_t status = kIOReturnSuccess;

    uint64_t curLba = block;
    uint64_t remBlks = nblks;
    while (remBlks > 0) {
        const uint32_t chunk = (remBlks > kMaxChunkBlocks) ? kMaxChunkBlocks : static_cast<uint32_t>(remBlks);
        const uint64_t chunkBytes = static_cast<uint64_t>(chunk) * kBlockSize;

        if (!isRead) {
            const uint64_t copied = ioMemDescReadBytes(buffer, doneBytes, gIoBuf, chunkBytes);
            if (copied != chunkBytes) {
                status = kIOReturnIOError;
                break;
            }
        }

        if (!transferBlocksLocked(curLba, chunk, isRead, gIoBuf)) {
            gSd.ioErrors++;
            // Check if card was pulled mid-transfer
            if (!readCardDetectRaw()) {
                powerDownCardLocked();
                status = kIOReturnNoMedia;
            } else {
                status = kIOReturnIOError;
            }
            break;
        }

        if (isRead) {
            const uint64_t copied = ioMemDescWriteBytes(buffer, doneBytes, gIoBuf, chunkBytes);
            if (copied != chunkBytes) {
                status = kIOReturnIOError;
                break;
            }
            gSd.ioReads += chunk;
        } else {
            gSd.ioWrites += chunk;
        }

        doneBytes += chunkBytes;
        curLba    += chunk;
        remBlks   -= chunk;
    }

    IOLockUnlock(gSd.lock);
    ioStorageComplete(completion, status, doneBytes);
    return kIOReturnSuccess;
}

} // extern "C"
