// SPDX-License-Identifier: BSD-2-Clause-Patent
// Run the staged NT36536 firmware loader and SPI writer against a byte-level device.
#include <algorithm>
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>
#include "FirmwareFixture.h"
#include "FcTouchImage.h"
#include "GeniSpi.h"
#include "TouchDmaSmmu.h"

#define MIN(a,b) std::min(a,b)
#define OSSafeReleaseNULL(p) ((p) = nullptr)
static void IOLog(const char *, ...) {}
static uint64_t nowMs() { return 0; }
using erhai::imageSize;
static uint8_t image[258048];
static bool early;
static void firmware(bool older) {
    early = older;
    fixture::make(image, older);
}
static constexpr uint8_t trim[] = {0,0,0x15,0x0e,0,0x23,0x65,0x03};
struct IOBufferMemoryDescriptor { const void *getBytesNoCopy() { return image; } };

struct ErhaiTouchHID {
    bool geniDmaActive = false, dmaSeClocked = false, dmaSmmuPinRetained = false;
    uint32_t geniClockHz = 9600000, dmaFailCount = 0, dmaWakeRebinds = 0, stopping = 0;
    uint64_t dmaXferCount = 0;
    void *smmuMap = nullptr, *geniSeMap = nullptr, *geniQupMap = nullptr, *geniGccMap = nullptr;
    uintptr_t smmuVa = 0;
    void *geniSe = nullptr, *geniQup = nullptr, *geniGcc = nullptr;
    bool sleep = false, penKnown = true, wide = false, pins = false, ready = true, control = false;
    uint8_t bootFwVer = 0;
    struct { uint8_t expectedFwVer; } wakeState{};
    unsigned loads = 0, checks = 0, stops = 0, starts = 0, burst = 0;
    unsigned failAt = 0, sleepAt = 0, stopAt = 0, dmaCommands = 0, gpioCommands = 0;
    unsigned seenHigh = 0, seenLow = 0, mismatched = 0, trimByte = 0;
    unsigned flipTrim = sizeof(trim), crcWords = 0;
    bool badInfo = false;
    void setProperty(const char *name, uint64_t v, unsigned) {
        if (!strcmp(name, "Y700TouchDmaBurstBytes")) burst = unsigned(v);
    }
    void setProperty(const char *name, bool value) {
        if (!strcmp(name, "Y700TouchGpioControl")) control = value;
    }
    void setProperty(const char *, const char *) {}
    bool dmaMapMmio() { ++starts; return true; }
    bool dmaInstallSmmu() { return true; }
    bool geniDmaConfigureClockAndProbe(bool) { return dmaSeClocked = true; }
    void configureGeniDmaPins() { pins = true; }
    void configureBitbangPins() { pins = false; }
    void mmioWr(void *, uint32_t, uint32_t) { assert(false); }
    bool geniDmaQuiesceSe() { ++stops; return true; }
    bool dmaDetachSmmu() { return true; }
    void dmaDropBackingIfSafe() {}
    void releasePen() {}
    void cancelAllTouches() {}
    bool shouldSleep() { return sleep; }
    void IOSleep(unsigned ms) {
        if (ms == 500) {
            ++loads;
            assert(loads == 1 || (!geniDmaActive && !pins && stops == 1));
        }
    }
    void applyPenScan() { assert(!penKnown && wide); }
    void sampleBus(unsigned) { trimByte = 0; }
    template<bool = false> uint8_t byte(uint8_t) {
        assert(trimByte < sizeof(trim));
        const auto index = trimByte++;
        return trim[index] ^ (index == flipTrim);
    }

    // Decode the two SPI commands independently of the writer. Every byte must
    // match the source, in order, with no hole, overlap, or part overrun.
    unsigned part = 0, offset = 0, page = 0;
    bool expectPage = true;
    void capture(const uint8_t *data, unsigned n) {
        const struct { unsigned addr, src, size; } ranges[] = {
            {0,0x250,early ? 127144u : 130092u}, {0x100000,0x22000,0x158c0}, {0x1158c0,0,0x100}, {0x1159c0,0x100,0x100}
        };
        assert(part < 4 && pins == geniDmaActive);
        if (expectPage) {
            assert(n == 3 && data[0] == 0xff);
            page = (unsigned(data[1]) << 15) | (unsigned(data[2]) << 7);
        } else {
            const auto &range = ranges[part];
            assert(n > 1 && (data[0] & 0x80));
            const unsigned addr = page | (data[0] & 127);
            assert(addr == range.addr + offset && n-1 <= range.size-offset);
            assert(n-1 <= (burst ? 4096 - addr%4096 : 1024));
            assert(!memcmp(data+1, image+range.src+offset, n-1));
            offset += n-1;
            if (offset == range.size) { ++part; offset = 0; }
        }
        expectPage = !expectPage;
    }
    bool sram = false;
    void word(uint32_t addr, unsigned v, unsigned bytes = 1) {
        if (addr == 0x1fb43e && v == 0x69) { sram = false; crcWords = 0; }
        if (addr >= 0x1fcc30 && addr < 0x1fcc50) {
            // FC cascade CRC bank: destination, last byte offset, CRC, for both images.
            const unsigned words[] = {0, early ? 0x1f0a7u : 0x1fc2bu, early ? 0xb4fdadf3u : 0xc9bbe411u,
                                      0x100000, 0x158bf, early ? 0x2d408d74u : 0x47059e2fu};
            assert(crcWords < 6 && v == words[crcWords] && bytes == (crcWords % 3 == 2 ? 4u : 3u));
            assert(addr == 0x1fcc30 + (crcWords / 3) * 16 + (crcWords % 3) * 4);
            ++crcWords;
        }
        if (addr == 0x1fc825) {
            assert(v == 0x56 && crcWords == 6);
            part = offset = 0;
            expectPage = sram = true;
        }
    }
    bool readFailed(const char *, const uint8_t *, unsigned) { return false; }
    void read(uint32_t addr, uint8_t *data, unsigned n) {
        memset(data, 0, n);
        if (addr == 0x1fc825) {
            assert(part == 4 && expectPage);
            sram = false;
            ++checks;
            *data = ready ? 0 : 1;
        }
        if (addr == 0x130960) *data = 0xa0;
        if (addr == 0x130978) { data[0] = 1; data[1] = badInfo ? 253 : 254; data[12] = 0xf1; }
    }

    std::vector<uint8_t> gpio;
    struct FastSpiOps { ErhaiTouchHID *self; };
    struct { void setRaw(bool) {} } bus[1];
    static constexpr int mosi = 0, miso = 0;
    void begin() { gpio.clear(); }
    void spiWriteByte(FastSpiOps &, uint8_t value, bool &) { gpio.push_back(value); }
    void end() {
        if (sram) { ++gpioCommands; capture(gpio.data(), unsigned(gpio.size())); }
    }
    bool geniDmaXfer(const uint8_t *prefix, unsigned pre, const uint8_t *data,
                     unsigned n, uint8_t *rx, unsigned skip, unsigned want) {
        using namespace erhaitouch::genispi;
        using namespace erhaitouch::dmasmmu;
        assert(geniDmaActive && !sleep && !stopping);
        if (rx) {
            assert(!skip && want == sizeof(trim));
            memcpy(rx, trim, want);
            if (flipTrim < want) rx[flipTrim] ^= 1;
            return true;
        }
        if (!sram) return true;
        ++dmaCommands;
        if (dmaCommands == failAt) return false;
        // Exercise the actual transport, including prefix packing and cache clean.
        uint8_t tx[kDmaBufBytes], unusedRx[kDmaBufBytes];
        unsigned clean = 0, armed = 0;
        auto rd = [](uint32_t reg) {
            return reg == kDmaModeEn ? kDmaModeEnable : reg == kDmaTxIrqStat ? kDmaDone : 0u;
        };
        auto wr = [&](uint32_t reg, uint32_t value) {
            if (reg == kDmaTxLen) {
                assert(!armed && clean == value && value == pre+n);
                armed = value;
                capture(tx, value);
            }
        };
        auto unexpected = [](void *, size_t) { assert(false); };
        assert(dmaTransfer(rd, wr, [] { return 0u; }, [](uint32_t) { assert(false); },
                           [&](void *p, size_t bytes) { assert(p == tx); clean = unsigned(bytes); },
                           unexpected, unexpected, tx, kTxIovaBase, unusedRx, kRxIovaBase, kDmaBufBytes,
                           prefix, pre, data, n, nullptr, 0, 0));
        assert(armed);
        sleep = dmaCommands == sleepAt;
        stopping = dmaCommands == stopAt;
        return true;
    }
#include "Write.inc"
#include "DmaLifecycle.inc"
    bool download(const uint8_t *);
};
#include "Download.inc"

// Exercise the exact staged download path. Header rejection must precede reset and both transports.
static void badHeaders() {
    using y7source::FirmwarePart;
    using y7source::firmwareParts;
    FirmwarePart parts[4]{};
    firmware(false);
    assert(!firmwareParts(nullptr, imageSize, parts));
    for (unsigned n : {0u, 31u, 0x100u, 0x1ffu, 0x24fu, 0x378bfu, 253952u, imageSize-1, imageSize+1})
        assert(!firmwareParts(image, n, parts));
    auto refuse = [&] {
        assert(!firmwareParts(image, sizeof(image), parts));
        ErhaiTouchHID d;
        assert(!d.download(image) && !d.loads && !d.crcWords && !d.dmaCommands && !d.gpioCommands);
        assert(!d.trimByte && !d.checks && !d.bootFwVer);
    };
    for (bool older : {false, true}) {
        firmware(older);
        assert(firmwareParts(image, sizeof(image), parts));
        assert(parts[0].offset == 0x250 && parts[1].offset == 0x22000);
        assert(parts[0].size == (older ? 127144u : 130092u));
        assert(parts[2].addr == 0x1158c0 && parts[3].addr == 0x1159c0);
        for (unsigned i = 0; i < 32; ++i) {
            image[0x100+i] ^= 1;
            refuse();
            image[0x100+i] ^= 1;
        }
        // The arrays must not publish a partial result on error.
        FirmwarePart saved[4];
        memcpy(saved, parts, sizeof(parts));
        static constexpr struct { unsigned field, value; } bad[] = {
            {0, 0}, {0, 0x200}, {4, 1}, {8, 0}, {8, 0xffffffff}, {8, 0x22000-0x250},
            {12, 0x1000}, {12, 0xffffff00}, {12, 0x22001}, {16, 0}, {16, 0x1000000},
            {20, 0}, {20, 0xffffffff}, {20, 253952-0x22000}, {24, 0}, {28, 0},
            {0xf0, 0x1158bf}, {0xf0, 0x1158c1}, {0xf4, 0xfe}, {0xf4, 0xffffffff}, {0xf8, 1},
            {0x1f0, 0x1159bf}, {0x1f0, 0x1159c1}, {0x1f4, 0x100}, {0x1f4, 0xffffffff}, {0x1f8, 0}
        };
        for (auto row : bad) {
            firmware(older);
            fixture::le32(image, row.field, row.value);
            if (row.field < 32) fixture::le32(image, 0x100+row.field, row.value);
            refuse();
            assert(!memcmp(saved, parts, sizeof(parts)));
        }
        // Both size fields are inclusive. Keep the INFO chain valid when
        // testing the lower bound so adjacency alone cannot reject DLM.
        for (unsigned length : {4095u, 4096u}) {
            for (unsigned field : {8u, 20u}) {
                firmware(older);
                fixture::le32(image, field, length-1);
                fixture::le32(image, 0x100+field, length-1);
                if (field == 20) {
                    fixture::le32(image, 0xf0, 0x100000+length);
                    fixture::le32(image, 0x1f0, 0x100100+length);
                }
                if (length == 4095) refuse();
                else {
                    assert(firmwareParts(image, sizeof(image), parts));
                    assert(parts[field == 20].size == length);
                }
            }
        }
        // Keep addresses mutually consistent but spill DLM into the 4 KiB padding.
        firmware(older);
        constexpr unsigned end = 253952 - 0x22000 + 1;
        fixture::le32(image, 20, end - 1); fixture::le32(image, 0x114, end - 1);
        fixture::le32(image, 0xf0, 0x100000 + end); fixture::le32(image, 0x1f0, 0x100100 + end);
        refuse();
        for (unsigned i : {253952u, imageSize - 1}) {
            firmware(older);
            image[i] = 1;
            refuse();
        }
    }
    puts("PASS FC header length, duplicate, overlap, bounds, CRC presence, SRAM placement and padding");
}

int main() {
    badHeaders();
    firmware(true);
    for (bool fast : {false, true}) {
        ErhaiTouchHID d;
        if (fast) d.startDma();
        assert(d.download(image) && d.loads == 1 && d.checks == 1 && d.crcWords == 6);
        if (d.geniDmaActive) assert(!d.gpioCommands && d.dmaCommands == (d.burst ? 112u : 428u));
        else assert(!d.dmaCommands && d.gpioCommands == 428);
    }
    puts("PASS synthetic .073 header: distinct CRC words and exact SPI partitions");
    firmware(false);
    IOBufferMemoryDescriptor fw;
    for (bool requestDma : {false, true}) {
        for (unsigned index = 2; index < sizeof(trim); ++index) {
            ErhaiTouchHID d;
            if (requestDma) d.startDma();
            d.flipTrim = index;
            const unsigned attempts = d.geniDmaActive && index != 4 ? 2 : 1;
            assert(d.loadController(&fw) == (index == 4)); // third trim byte is unmasked
            assert(d.loads == attempts);
            if (index != 4) assert(!d.gpioCommands && !d.dmaCommands && !d.checks && !d.bootFwVer);
        }
        ErhaiTouchHID d;
        if (requestDma) d.startDma();
        d.badInfo = true;
        const unsigned attempts = d.geniDmaActive ? 2 : 1;
        assert(!d.loadController(&fw) && !d.bootFwVer && !d.wide && d.checks == d.loads);
        assert(d.loads == attempts);
    }
    puts("PASS FC trim mask, CRC banks and refusal on invalid firmware version pair");
    ErhaiTouchHID gpio, dma;
    assert(gpio.loadController(&fw) && gpio.gpioCommands == 434 && !gpio.starts && !gpio.dmaCommands);
    dma.startDma();
    assert(dma.loadController(&fw) && dma.checks == 1 && dma.loads == 1);
#ifdef Y700_TOUCH_DMA_BURST
    assert(dma.burst == 4096 && dma.dmaCommands == 112 && !dma.gpioCommands);
    for (unsigned i = 1; i <= dma.dmaCommands; ++i) {
        ErhaiTouchHID failed;
        failed.startDma();
        failed.failAt = i;
        assert(failed.loadController(&fw) && !failed.geniDmaActive && !failed.burst);
        assert(failed.loads == 2 && failed.checks == 1 && failed.dmaCommands == i && failed.gpioCommands == 434);
        for (bool stop : {false, true}) {
            ErhaiTouchHID cancelled;
            cancelled.startDma();
            (stop ? cancelled.stopAt : cancelled.sleepAt) = i;
            assert(!cancelled.loadController(&fw) && cancelled.dmaCommands == i);
            assert(!cancelled.gpioCommands && !cancelled.checks && cancelled.loads == 1);
        }
    }
    ErhaiTouchHID broken;
    broken.startDma();
    broken.ready = false;
    assert(!broken.loadController(&fw) && broken.loads == 2 && broken.checks == 400);
    puts("PASS 4 KiB DMA: 112 SRAM commands, all failures restart GPIO, 224 cancellations, refusal on missing ACK");
#elif defined(Y700_TOUCH_GPIO_CONTROL)
    assert(dma.control && !dma.starts && !dma.dmaCommands && dma.gpioCommands == 434);
    puts("PASS GPIO control: no DMA setup, 434 SRAM commands");
#else
    assert(!dma.burst && !dma.control && dma.dmaCommands == 434 && !dma.gpioCommands);
    puts("PASS 1 KiB DMA: 434 SRAM commands, exact data and addresses");
#endif
}
