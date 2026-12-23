// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "sdhc_hw.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

using namespace y700_sdhc;

// Pack a standard 128-bit CSD [127:0] into SDHCI's shifted R2 response registers r[0..3].
static void packR2From128(uint64_t hi64, uint64_t lo64, uint32_t r[4]) {
    // SDHCI stores bits [127:8] at [119:0].
    const uint64_t sLo = (lo64 >> 8) | (hi64 << 56);
    const uint64_t sHi = (hi64 >> 8);
    r[0] = static_cast<uint32_t>(sLo & 0xffffffffULL);
    r[1] = static_cast<uint32_t>(sLo >> 32);
    r[2] = static_cast<uint32_t>(sHi & 0xffffffffULL);
    r[3] = static_cast<uint32_t>(sHi >> 32);
}

static void testClocksAndPins() {
    static_assert(kTlmmSdcc2On == 0x00001e92u, "TLMM SDC2 ON mismatch");
    static_assert(kTlmmSdcc2Off == 0x00000a00u, "TLMM SDC2 OFF mismatch");

    static_assert(kClk400kHz.cfg == 0x2017u, "400kHz CFG");
    static_assert(kClk400kHz.m == 1u && kClk400kHz.n == 0xfcu && kClk400kHz.d == 0xfbu, "400kHz MND");
    static_assert(rcgEffectiveHz(kClk400kHz) == 400000ULL, "400kHz math");

    static_assert(kClk25MHz.cfg == 0x0617u, "25MHz CFG");
    static_assert(rcgEffectiveHz(kClk25MHz) == 25000000ULL, "25MHz math");

    static_assert(kClk50MHz.cfg == 0x060bu, "50MHz CFG");
    static_assert(rcgEffectiveHz(kClk50MHz) == 50000000ULL, "50MHz math");
}

static void testCmdDb() {
    uint8_t buf[512] = {};
    auto* hdr = reinterpret_cast<CmdDbHeader*>(buf);
    hdr->version = 1;
    hdr->magic = kCmdDbMagic;
    hdr->header[0].slv_id = 4; // VRM
    hdr->header[0].header_offset = 0;
    hdr->header[0].cnt = 2;

    auto* ents = reinterpret_cast<CmdDbEntry*>(buf + sizeof(CmdDbHeader));
    memcpy(ents[0].id, "ldob8", 5);
    ents[0].addr = 0x407c0u;
    memcpy(ents[1].id, "ldob9", 5);
    ents[1].addr = 0x40800u;

    assert(cmdDbLookup(buf, sizeof(buf), "ldob8") == 0x407c0u);
    assert(cmdDbLookup(buf, sizeof(buf), "ldob9") == 0x40800u);
    assert(cmdDbLookup(buf, sizeof(buf), "ldob7") == 0u);
    hdr->magic = 0xdeadbeefu;
    assert(cmdDbLookup(buf, sizeof(buf), "ldob9") == 0u);
}

static void testCsdAndCid() {
    // 1. CSD v2.0: 32 GiB card => C_SIZE = 65535 => (65536 * 1024) = 67,108,864 sectors
    {
        uint64_t hi = (1ULL << (126 - 64)); // csd_structure = 1
        uint64_t cSize = 65535ULL;
        hi |= (cSize >> 16);                // bits [69:64]
        uint64_t lo = (cSize & 0xffffULL) << 48; // bits [63:48]
        uint32_t r[4];
        packR2From128(hi, lo, r);
        uint64_t sectors = 0;
        assert(decodeCsdSectors(r, &sectors) == 1);
        assert(sectors == 65536ULL * 1024ULL);
    }

    // 2. CSD v2.0: 512 GiB SDXC card => C_SIZE = 1048575 => 1,073,741,824 sectors
    {
        uint64_t hi = (1ULL << (126 - 64));
        uint64_t cSize = 1048575ULL;
        hi |= (cSize >> 16);
        uint64_t lo = (cSize & 0xffffULL) << 48;
        uint32_t r[4];
        packR2From128(hi, lo, r);
        uint64_t sectors = 0;
        assert(decodeCsdSectors(r, &sectors) == 1);
        assert(sectors == 1048576ULL * 1024ULL);
    }

    // 3. CSD v1.0: 2 GiB SDSC card => READ_BL_LEN=10 (1024B), C_SIZE=4095, C_SIZE_MULT=7
    // bytes = 4096 * 2^9 * 1024 = 2 GiB = 4,194,304 sectors
    {
        uint64_t hi = (10ULL << (80 - 64)) | (4095ULL >> 2); // bits [73:64]
        uint64_t lo = ((4095ULL & 3ULL) << 62) | (7ULL << 47);
        uint32_t r[4];
        packR2From128(hi, lo, r);
        uint64_t sectors = 0;
        assert(decodeCsdSectors(r, &sectors) == 0);
        assert(sectors == 4194304ULL);
    }

    // 4. CID decode: MID=0x03 (SanDisk), PNM="SD128"
    {
        uint64_t hi = (0x03ULL << (120 - 64)) |
                      (static_cast<uint64_t>('S') << (96 - 64)) |
                      (static_cast<uint64_t>('D') << (88 - 64)) |
                      (static_cast<uint64_t>('1') << (80 - 64)) |
                      (static_cast<uint64_t>('2') << (72 - 64)) |
                      (static_cast<uint64_t>('8') << (64 - 64));
        uint32_t r[4];
        packR2From128(hi, 0, r);
        uint8_t mid = 0;
        char pnm[6] = {};
        decodeCidProduct(r, &mid, pnm);
        assert(mid == 0x03);
        assert(strcmp(pnm, "SD128") == 0);
    }
}

int main() {
    testClocksAndPins();
    testCmdDb();
    testCsdAndCid();
    printf("PASS test_sdhc (clocks, TLMM, cmd-db, CSD v1/v2, CID)\n");
    return 0;
}
