// SPDX-License-Identifier: LicenseRef-MITNC-1.0
// Host tests only. Timing parameters contain no display identity or EDID bytes.
#pragma once
static void testModeBudgetY700() {
    using namespace sm8750dp;
    constexpr DpLink link{kDpHbr3Khz, 4};
    constexpr uint64_t payload = dpLinkPayloadKbps(link);
    static_assert(payload == 25920000);
    constexpr uint64_t innerEnd = erhaidpext::kBase + 7616ull * 3040;
    constexpr uint64_t available = erhaidpext::kEnd - ((innerEnd + 16383) & ~16383ull);
    constexpr uint64_t qhdFrame = 2560ull * 1440 * 4;
    static_assert(qhdFrame < available && 2 * qhdFrame > available);
    static_assert(2 * erhaidpext::kFramebufferBytes <= available);
    struct Mode {
        uint32_t hz, pixelKhz;
        uint16_t hfp, hsync, vblank;
        uint32_t valid, mvid;
    };
    for (const auto &m : {
        Mode{60, 241700, 48,32,41,15, 9778},
        Mode{120,486330, 32,64,50,29,19674},
        Mode{144,580080, 48,32,41,35,23467},
        Mode{200,805660, 48,32,41,48,32592},
        Mode{240,972680, 48,32,50,58,39349},
        Mode{260,1053730,48,32,50,63,42628}
    }) {
        const DpTiming t{m.pixelKhz,2560,160,m.hfp,m.hsync,1440,m.vblank,3,5,true,false};
        const uint64_t rgbKbps = uint64_t(m.pixelKhz) * 24;
        const uint64_t symbols = (rgbKbps * kDpTuSize + payload - 1) / payload;
        const uint64_t pixels = 2720ull * (1440 + m.vblank);
        CHECK((uint64_t(m.pixelKhz) * 1000 + pixels / 2) / pixels == m.hz);
        CHECK(validDpTiming(t) && edidModeFits(t,link));
        CHECK(symbols == m.valid);
        CHECK((uint64_t(m.pixelKhz) * kDpNvid + link.rateKhz / 2) / link.rateKhz == m.mvid);
        DpMsaTu msa{};
        const bool fit = computeDpMsaTu(t,link,msa);
        CHECK(fit == (m.valid <= kDpTuMaxValidSymbols));
        if (fit) CHECK(msa.validSymbols == m.valid && msa.mvid == m.mvid && msa.nvid == kDpNvid);
        EdidInfo info{};
        info.modeCount = 1;
        info.modes[0] = {t,0,true};
        // Two pixels per DPU clock still consume the entire wire budget.
        const auto supported=buildDpExternalModes(info,link,DpPixelFormat::Rgb8);
        const auto *actual=y700dp::select(supported);
        CHECK(bool(actual)==(m.hz<=240));
        if (actual) {
            auto wire=y700dp::entry(*actual,1000);
            CHECK(erhaidpext::wideBus(wire)==(m.hz>144));
            const auto bus=erhaidpext::busTiming(wire);
            CHECK(bus.pixelHz==m.pixelKhz*(m.hz>144?500u:1000u));
            CHECK((bus.width+bus.hfp+bus.hbp+bus.hsync)*(m.hz>144?2u:1u)==2720);
            CHECK(wire.pixelHz==m.pixelKhz*1000 && wire.width==2560);
        }
        printf("QHD %uHz %u kHz RGB8 %u kbit/s TU %u/64 MVID %u model-fit %d\n",
               m.hz,m.pixelKhz,unsigned(rgbKbps),m.valid,m.mvid,int(fit));
    }
}
