// SPDX-License-Identifier: BSD-2-Clause-Patent
// Lenovo Legion Y700 Gen 4 (TB322FU / SM8750) SDCC2 / SDHCI-MSM v5 hardware constants & pure decoders.
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace y700_sdhc {

// ---------------------------------------------------------------------------
// SM8750 / TB322FU Physical Addresses (verified from live.dts + mainline Linux)
// ---------------------------------------------------------------------------
static constexpr uint64_t kCmdDbPhys       = 0x81c60000ULL;
static constexpr uint64_t kCmdDbSize       = 0x00020000ULL;

static constexpr uint64_t kGccSdcc2Phys    = 0x00114000ULL; // GCC 0x00100000 + 0x14000
static constexpr uint64_t kGccSdcc2Size    = 0x00001000ULL;

static constexpr uint64_t kTlmmSdcc2Phys   = 0x0f1db000ULL; // TLMM 0x0f100000 + 0xdb000 (SDC2_HDRV_PULL_CTL)
static constexpr uint64_t kTlmmCdGpioPhys  = 0x0f137000ULL; // TLMM 0x0f100000 + 55 * 0x1000 (GPIO 55 CD)
static constexpr uint64_t kTlmmPageSize    = 0x00001000ULL;

static constexpr uint64_t kSdhciPhys       = 0x08804000ULL; // sdhci@8804000 (qcom,sdhci-msm-v5)
static constexpr uint64_t kSdhciSize       = 0x00001000ULL;

// ---------------------------------------------------------------------------
// RPMh VRM Regulator Offsets & Parameters (ldob9 = VDD, ldob8 = VDD-IO)
// ---------------------------------------------------------------------------
static constexpr uint32_t kRpmhStateActive = 0;
static constexpr uint32_t kVrmRegVoltage   = 0x0; // mV
static constexpr uint32_t kVrmRegEnable    = 0x4; // 0=off, 1=on
static constexpr uint32_t kVrmRegMode      = 0x8; // 7=NPM (normal power mode)
static constexpr uint32_t kVrmModeNpm      = 7;
static constexpr uint32_t kVddMv           = 2960;
static constexpr uint32_t kVddIoMv         = 2960;

// ---------------------------------------------------------------------------
// TLMM SDC2_HDRV_PULL_CTL (0x0f1db000) & GPIO 55 Card Detect (0x0f137000)
// ---------------------------------------------------------------------------
// pinctrl-sm8750.c:
//   sdc2_clk:  pull_bit=14, drv_bit=6
//   sdc2_cmd:  pull_bit=11, drv_bit=3
//   sdc2_data: pull_bit=9,  drv_bit=0
// Pull encoding: 0=no-pull, 1=pull-down, 2=keeper, 3=pull-up
// Drive encoding: (mA / 2) - 1  => 2mA=0, 4mA=1, 6mA=2, 8mA=3, 10mA=4, 12mA=5, 14mA=6, 16mA=7
static constexpr uint32_t makeSdcc2PinCtl(
    uint32_t clkPull, uint32_t clkDrv,
    uint32_t cmdPull, uint32_t cmdDrv,
    uint32_t datPull, uint32_t datDrv) {
    return ((clkPull & 3u) << 14) |
           ((cmdPull & 3u) << 11) |
           ((datPull & 3u) << 9)  |
           ((clkDrv  & 7u) << 6)  |
           ((cmdDrv  & 7u) << 3)  |
           ((datDrv  & 7u) << 0);
}

// Active: clk=no-pull/6mA, cmd=pull-up/6mA, data=pull-up/6mA => 0x00001e92
static constexpr uint32_t kTlmmSdcc2On  = makeSdcc2PinCtl(0, 2, 3, 2, 3, 2);
// Sleep/Off: clk=no-pull/2mA, cmd=pull-down/2mA, data=pull-down/2mA => 0x00000a00
static constexpr uint32_t kTlmmSdcc2Off = makeSdcc2PinCtl(0, 0, 1, 0, 1, 0);

static constexpr uint32_t kTlmmGpioCfg      = 0x00;
static constexpr uint32_t kTlmmGpioInOut    = 0x04;
// GPIO 55: func=0 (GPIO), pull-up (3), 2mA (0), input (oe=0)
static constexpr uint32_t kTlmmCdCfgInputPu = 0x00000003u;

// ---------------------------------------------------------------------------
// GCC SDCC2 Clocks & Reset (offsets from kGccSdcc2Phys = 0x00114000)
// ---------------------------------------------------------------------------
static constexpr uint32_t kGccSdcc2Bcr      = 0x000;
static constexpr uint32_t kGccSdcc2AppsCbcr = 0x004;
static constexpr uint32_t kGccSdcc2AhbCbcr  = 0x014;
static constexpr uint32_t kGccSdcc2CmdRcgr  = 0x01c;
static constexpr uint32_t kGccSdcc2CfgRcgr  = 0x020;
static constexpr uint32_t kGccSdcc2M        = 0x024;
static constexpr uint32_t kGccSdcc2N        = 0x028;
static constexpr uint32_t kGccSdcc2D        = 0x02c;

static constexpr uint32_t kCbcrEnable       = 1u << 0;
static constexpr uint32_t kCbcrClkOff       = 1u << 31;
static constexpr uint32_t kRcgCmdUpdate     = 1u << 0;
static constexpr uint32_t kRcgCmdRootEn     = 1u << 1;
static constexpr uint32_t kRcgCmdRootOff    = 1u << 31;

struct RcgConfig {
    uint32_t hz;
    uint32_t cfg; // (mode << 12) | (src_sel << 8) | hid_div
    uint32_t m;
    uint32_t n;   // ~(N - M) & 0xff when dual-edge
    uint32_t d;   // ~(2 * D) & 0xff (with 50% duty, ~(N) & 0xff)
};

// SM8750 gcc_parent_map_8:
//   src_sel = 0 => BI_TCXO (19.2 MHz)
//   src_sel = 6 => GCC_GPLL0_OUT_EVEN (300 MHz)
// Effective freq:
//   bypass (mode=0): src / ((hid_div + 1) / 2)
//   dual-edge (mode=2): src * M / N / ((hid_div + 1) / 2)

static constexpr uint32_t makeRcgCfg(uint32_t mode, uint32_t srcSel, uint32_t hidDiv) {
    return ((mode & 3u) << 12) | ((srcSel & 7u) << 8) | (hidDiv & 0x1fu);
}

// 400 kHz: 19.2 MHz * (1/4) / 12 = 400,000 Hz (hid_div = 2*12-1 = 23, mode=2, M=1, N=4)
static constexpr RcgConfig kClk400kHz = {
    400000u,
    makeRcgCfg(2u, 0u, 23u),
    1u,
    static_cast<uint32_t>(~(4u - 1u)) & 0xffu, // 0xfc
    static_cast<uint32_t>(~4u) & 0xffu,        // 0xfb
};

// 25 MHz: 300 MHz / 12 = 25,000,000 Hz (hid_div = 2*12-1 = 23, mode=0, src=6)
static constexpr RcgConfig kClk25MHz = {
    25000000u,
    makeRcgCfg(0u, 6u, 23u),
    0u, 0u, 0u,
};

// 50 MHz: 300 MHz / 6 = 50,000,000 Hz (hid_div = 2*6-1 = 11, mode=0, src=6)
static constexpr RcgConfig kClk50MHz = {
    50000000u,
    makeRcgCfg(0u, 6u, 11u),
    0u, 0u, 0u,
};

static constexpr uint64_t rcgEffectiveHz(const RcgConfig& c) {
    const uint32_t mode   = (c.cfg >> 12) & 3u;
    const uint32_t srcSel = (c.cfg >> 8) & 7u;
    const uint32_t hid    = c.cfg & 0x1fu;
    const uint64_t srcHz  = (srcSel == 0u) ? 19200000ULL : (srcSel == 6u ? 300000000ULL : 0ULL);
    if (srcHz == 0ULL) return 0ULL;
    if (mode == 0u) {
        return (srcHz * 2ULL) / (hid + 1ULL);
    }
    if (mode == 2u) {
        const uint32_t nMinusM = (~c.n) & 0xffu;
        const uint32_t nVal = nMinusM + c.m;
        if (nVal == 0u) return 0ULL;
        return (srcHz * 2ULL * c.m) / (static_cast<uint64_t>(nVal) * (hid + 1ULL));
    }
    return 0ULL;
}

// ---------------------------------------------------------------------------
// Standard SDHCI Registers (offsets from kSdhciPhys = 0x08804000)
// ---------------------------------------------------------------------------
static constexpr uint32_t kRegBlockSize       = 0x04; // 16-bit
static constexpr uint32_t kRegBlockCount      = 0x06; // 16-bit
static constexpr uint32_t kRegArgument        = 0x08; // 32-bit
static constexpr uint32_t kRegTransferMode    = 0x0c; // 16-bit
static constexpr uint32_t kRegCommand         = 0x0e; // 16-bit
static constexpr uint32_t kRegResponse0       = 0x10; // 32-bit x4
static constexpr uint32_t kRegBuffer          = 0x20; // 32-bit PIO data port
static constexpr uint32_t kRegPresentState    = 0x24; // 32-bit
static constexpr uint32_t kRegHostControl     = 0x28; // 8-bit
static constexpr uint32_t kRegPowerControl    = 0x29; // 8-bit
static constexpr uint32_t kRegClockControl    = 0x2c; // 16-bit
static constexpr uint32_t kRegTimeoutControl  = 0x2e; // 8-bit
static constexpr uint32_t kRegSoftwareReset   = 0x2f; // 8-bit
static constexpr uint32_t kRegIntStatus       = 0x30; // 32-bit
static constexpr uint32_t kRegIntEnable       = 0x34; // 32-bit
static constexpr uint32_t kRegSignalEnable    = 0x38; // 32-bit
static constexpr uint32_t kRegHostControl2    = 0x3e; // 16-bit
static constexpr uint32_t kRegCapabilities    = 0x40; // 32-bit
static constexpr uint32_t kRegHostVersion     = 0xfe; // 16-bit

// Present State bits
static constexpr uint32_t kPrsCmdInhibit      = 1u << 0;
static constexpr uint32_t kPrsDataInhibit     = 1u << 1;
static constexpr uint32_t kPrsSpaceAvail      = 1u << 10;
static constexpr uint32_t kPrsDataAvail       = 1u << 11;

// Transfer Mode bits
static constexpr uint16_t kXferBlkCntEn       = 1u << 1;
static constexpr uint16_t kXferRead           = 1u << 4;
static constexpr uint16_t kXferMulti          = 1u << 5;

// Command register bits
static constexpr uint16_t kCmdRespNone        = 0x00;
static constexpr uint16_t kCmdRespLong        = 0x01; // 136-bit (R2)
static constexpr uint16_t kCmdRespShort       = 0x02; // 48-bit (R1/R3/R6/R7)
static constexpr uint16_t kCmdRespShortBusy   = 0x03; // 48-bit with busy (R1b)
static constexpr uint16_t kCmdCrc             = 0x08;
static constexpr uint16_t kCmdIndex           = 0x10;
static constexpr uint16_t kCmdData            = 0x20;
static constexpr uint16_t kCmdAbort           = 0xc0;

// Host Control 1 bits
static constexpr uint8_t  kHostCtrl4Bit       = 1u << 1;
static constexpr uint8_t  kHostCtrlHiSpd      = 1u << 2;

// Power Control bits
static constexpr uint8_t  kPwrOn              = 0x01;
static constexpr uint8_t  kPwr300V            = 0x0c; // 6 << 1
static constexpr uint8_t  kPwr330V            = 0x0e; // 7 << 1

// Clock Control bits
static constexpr uint16_t kClkIntEn           = 1u << 0;
static constexpr uint16_t kClkIntStable       = 1u << 1;
static constexpr uint16_t kClkCardEn          = 1u << 2;

// Software Reset bits
static constexpr uint8_t  kResetAll           = 1u << 0;
static constexpr uint8_t  kResetCmd           = 1u << 1;
static constexpr uint8_t  kResetData          = 1u << 2;

// Interrupt Status bits
static constexpr uint32_t kIntResponse        = 1u << 0;
static constexpr uint32_t kIntDataEnd         = 1u << 1;
static constexpr uint32_t kIntSpaceAvail      = 1u << 4;
static constexpr uint32_t kIntDataAvail       = 1u << 5;
static constexpr uint32_t kIntError           = 1u << 15;
static constexpr uint32_t kIntErrorMask       = 0xffff8000u;
static constexpr uint32_t kIntStatusEnableAll = 0x03ff00fbu;

// ---------------------------------------------------------------------------
// Qualcomm SDHCI-MSM v5 Vendor Registers (offsets from kSdhciPhys)
// ---------------------------------------------------------------------------
static constexpr uint32_t kMsmVendorSpec      = 0x20c;
static constexpr uint32_t kMsmVendorCaps0     = 0x21c;
static constexpr uint32_t kMsmPwrctlStatus    = 0x240;
static constexpr uint32_t kMsmPwrctlMask      = 0x244;
static constexpr uint32_t kMsmPwrctlClear     = 0x248;
static constexpr uint32_t kMsmPwrctlCtl       = 0x24c;
static constexpr uint32_t kMsmVendorSpec3     = 0x250;
static constexpr uint32_t kMsmCoreMciVersion  = 0x318;

static constexpr uint32_t kMsmVendorPorVal    = 0x00000a9cu;
static constexpr uint32_t kMsmClkPwrsave      = 1u << 1;
static constexpr uint32_t kMsmHcMclkSelMask   = 3u << 8;
static constexpr uint32_t kMsmHcMclkSelDflt   = 2u << 8;
static constexpr uint32_t kMsmIoPadPwrSwEn    = 1u << 15;
static constexpr uint32_t kMsmIoPadPwrSw      = 1u << 16;
static constexpr uint32_t kMsmHcSelectInEn    = 1u << 18;
static constexpr uint32_t kMsmHcSelectInMask  = 7u << 19;
static constexpr uint32_t kMsmCanVdd300       = 1u << 25;
static constexpr uint32_t kMsmPwrsaveDll      = 1u << 3;

static constexpr uint32_t kMsmPwrBusOff       = 1u << 0;
static constexpr uint32_t kMsmPwrBusOn        = 1u << 1;
static constexpr uint32_t kMsmPwrIoLow        = 1u << 2;
static constexpr uint32_t kMsmPwrIoHigh       = 1u << 3;
static constexpr uint32_t kMsmPwrIntMask      = 0x0fu;
static constexpr uint32_t kMsmPwrBusSuccess   = 1u << 0;
static constexpr uint32_t kMsmPwrIoSuccess    = 1u << 2;

// ---------------------------------------------------------------------------
// cmd-db Parser (matches mainline Linux drivers/soc/qcom/cmd-db.c)
// ---------------------------------------------------------------------------
static constexpr uint32_t kCmdDbMagic = 0x0c0330dbu; // {0xdb, 0x30, 0x03, 0x0c}

struct CmdDbRscHdr {
    uint16_t slv_id;
    uint16_t header_offset;
    uint16_t data_offset;
    uint16_t cnt;
    uint16_t version;
    uint16_t reserved[3];
};

struct CmdDbHeader {
    uint32_t version;
    uint32_t magic;
    CmdDbRscHdr header[8];
    uint32_t checksum;
    uint32_t reserved;
};

struct CmdDbEntry {
    uint8_t  id[8];
    uint32_t priority[2];
    uint32_t addr;
    uint16_t len;
    uint16_t offset;
};

static_assert(sizeof(CmdDbRscHdr) == 16, "CmdDbRscHdr size mismatch");
static_assert(sizeof(CmdDbHeader) == 144, "CmdDbHeader size mismatch");
static_assert(sizeof(CmdDbEntry) == 24, "CmdDbEntry size mismatch");

inline uint32_t cmdDbLookup(const void* base, size_t size, const char* name) {
    if (!base || !name || size < sizeof(CmdDbHeader)) return 0;
    const auto* bytes = static_cast<const uint8_t*>(base);
    const auto* hdr = reinterpret_cast<const CmdDbHeader*>(bytes);
    if (hdr->magic != kCmdDbMagic) return 0;

    uint8_t key[8] = {};
    for (size_t i = 0; i < 8 && name[i] != '\0'; ++i) {
        key[i] = static_cast<uint8_t>(name[i]);
    }

    const size_t dataBase = sizeof(CmdDbHeader);
    for (size_t s = 0; s < 8; ++s) {
        const CmdDbRscHdr& rsc = hdr->header[s];
        if (rsc.slv_id == 0 || rsc.cnt == 0) continue;
        const size_t entOff = dataBase + rsc.header_offset;
        const size_t entEnd = entOff + static_cast<size_t>(rsc.cnt) * sizeof(CmdDbEntry);
        if (entEnd > size) continue;
        const auto* ents = reinterpret_cast<const CmdDbEntry*>(bytes + entOff);
        for (uint16_t j = 0; j < rsc.cnt; ++j) {
            bool eq = true;
            for (size_t k = 0; k < 8; ++k) {
                if (ents[j].id[k] != key[k]) {
                    eq = false;
                    break;
                }
            }
            if (eq) return ents[j].addr;
        }
    }
    return 0;
}

// ---------------------------------------------------------------------------
// SDHCI R2 CSD / CID Bit Extraction
// ---------------------------------------------------------------------------
// SDHCI strips the 8-bit CRC+endbit from 136-bit R2 responses, so standard
// SD CSD/CID bit `b` (8..127) lives at bit `b - 8` of the 128-bit value
// `{r[3], r[2], r[1], r[0]}` (where r[0] = reg 0x10, ..., r[3] = reg 0x1c).
inline uint32_t r2Bits(const uint32_t r[4], uint32_t hi, uint32_t lo) {
    if (hi < lo || lo < 8 || hi > 127 || (hi - lo + 1) > 32) return 0;
    const uint32_t width = hi - lo + 1;
    const uint32_t shift = lo - 8;
    const uint32_t word  = shift >> 5;
    const uint32_t bit   = shift & 31u;
    uint64_t val = r[word] >> bit;
    if (bit + width > 32 && word + 1 < 4) {
        val |= static_cast<uint64_t>(r[word + 1]) << (32 - bit);
    }
    const uint64_t mask = (width == 32) ? 0xffffffffULL : ((1ULL << width) - 1ULL);
    return static_cast<uint32_t>(val & mask);
}

// Decode total 512-byte sector count from SDHCI R2 CSD response registers r[0..3].
// Returns CSD version (0=v1.0 SDSC, 1=v2.0 SDHC/SDXC, 2=v3.0 SDUC) or -1 on error.
inline int decodeCsdSectors(const uint32_t r[4], uint64_t* sectorsOut) {
    if (!sectorsOut) return -1;
    const uint32_t csdStruct = r2Bits(r, 127, 126);
    if (csdStruct == 0) {
        // CSD v1.0 (SDSC): capacity = (C_SIZE + 1) * 2^(C_SIZE_MULT + 2) * 2^READ_BL_LEN
        const uint32_t readBlLen = r2Bits(r, 83, 80);
        const uint32_t cSize     = r2Bits(r, 73, 62);
        const uint32_t cSizeMult = r2Bits(r, 49, 47);
        if (readBlLen < 9 || readBlLen > 11) return -1;
        const uint64_t bytes = (static_cast<uint64_t>(cSize) + 1ULL)
                             << (cSizeMult + 2u + readBlLen);
        *sectorsOut = bytes >> 9;
        return 0;
    }
    if (csdStruct == 1) {
        // CSD v2.0 (SDHC/SDXC): C_SIZE = bits [69:48], capacity = (C_SIZE + 1) * 512 KiB
        const uint64_t cSize = r2Bits(r, 69, 48);
        *sectorsOut = (cSize + 1ULL) * 1024ULL;
        return 1;
    }
    if (csdStruct == 2) {
        // CSD v3.0 (SDUC): C_SIZE = bits [75:48], capacity = (C_SIZE + 1) * 512 KiB
        const uint64_t cSize = r2Bits(r, 75, 48);
        *sectorsOut = (cSize + 1ULL) * 1024ULL;
        return 2;
    }
    return -1;
}

inline void decodeCidProduct(const uint32_t r[4], uint8_t* midOut, char pnmOut[6]) {
    if (midOut) *midOut = static_cast<uint8_t>(r2Bits(r, 127, 120));
    if (pnmOut) {
        pnmOut[0] = static_cast<char>(r2Bits(r, 103, 96));
        pnmOut[1] = static_cast<char>(r2Bits(r, 95, 88));
        pnmOut[2] = static_cast<char>(r2Bits(r, 87, 80));
        pnmOut[3] = static_cast<char>(r2Bits(r, 79, 72));
        pnmOut[4] = static_cast<char>(r2Bits(r, 71, 64));
        pnmOut[5] = '\0';
        for (int i = 0; i < 5; ++i) {
            if (pnmOut[i] < 0x20 || pnmOut[i] > 0x7e) pnmOut[i] = '?';
        }
    }
}

} // namespace y700_sdhc
