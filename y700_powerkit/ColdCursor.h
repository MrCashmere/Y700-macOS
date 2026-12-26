// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include "DpuCursor.h"
#include "DpuSmmu.h"

namespace sm8750dpu::coldCursor {
// The cold replay list contains VIG0..3 and the CTL/LM route, but none
// of the DMA pipes. A live TB322FC cursor is a single DMA4 rectangle.
constexpr uint64_t ctl = kMdp + kCtlBase;
constexpr uint64_t pipe = kMdp + kPipes[cursor::kPipeIndex[0]].base;
constexpr uint32_t bit = cursor::kFetchBit[0];
constexpr bool dma(uint64_t pa) { return pa >= pipe && pa < pipe + 0x344; }

struct Saved {
    cursor::Target target{};
    cursor::PipeDefaults defaults{};

    // Compare the configuration that the flip driver would program. The
    // UBWC error clear is a command, and cannot serve as a readback word.
    template<class Read> bool matches(Read read) const {
        struct Verify {
            Read &get;
            bool ok = true;
            uint32_t rd(uint64_t pa) { return ok ? get(pa) : ~0u; }
            void wr(uint64_t pa, uint32_t expected) {
                if (!ok || pa == pipe + kUbwcError) return;
                ok = expected != ~0u && get(pa) == expected;
            }
        } check{read};
        cursor::program(check, ctl, {}, true, target, defaults);
        return check.ok;
    }

    template<class Read> bool capture(Read read) {
        const uint32_t active = read(ctl + kCtlPipeActive), fetch = read(ctl + kCtlFetchActive);
        if (((active ^ fetch) & bit) || ((active | fetch) & cursor::kFetchBit[1])) return false;
        if (!(active & bit)) return true;
        if (active != (0x30000u | bit) || fetch != active || read(ctl + kCtlLayerActive) != 3)
            return false;
        const uint32_t size = read(pipe + kSrcSize), xy = read(pipe + kSrcXy), out = read(pipe + kOutXy);
        const uint32_t x = xy & 0xffff, y = xy >> 16, w = size & 0xffff, h = size >> 16;
        const uint32_t addr = read(pipe + kSrc0Addr), pitch = read(pipe + kYStride0);
        if (!w || !h || x+w > cursor::kMaxDim || y+h > cursor::kMaxDim ||
            (out & 0xffff)+w > kPanelWidth || (out >> 16)+h > kPanelHeight ||
            (addr | pitch) & 15u || pitch > 0xffff || pitch < (x+w)*4 ||
            addr < smmu::kCursorWindowBase || addr >= smmu::cursorSlotIova(smmu::kCursorSlots))
            return false;
        const auto offset = (addr - smmu::kCursorWindowBase) % smmu::kCursorSlotBytes;
        if (offset + uint64_t(y+h-1)*pitch + (x+w)*4 + 4096 >
            smmu::kCursorSlotBytes - 4096ull*smmu::kGuardPages) return false;
        target.half[0] = {true, addr, pitch, uint16_t(x), uint16_t(y), uint16_t(out), uint16_t(out >> 16),
                          uint16_t(w), uint16_t(h)};
        defaults.fetchConfig = read(pipe + kFetchConfig);
        defaults.qosCtrl = read(pipe + kQosCtrl);
        return matches(read);
    }

    template<class Run> bool restore(Run &run) const {
        if (!target.visible()) return true;
        // CTL and LM are already in the generic replay. Restore only the
        // missing DMA4 words and confirm the whole route before CTL_FLUSH.
        struct Replay {
            Run &io;
            uint32_t rd(uint64_t pa) { return io.dpuWord(pa); }
            void wr(uint64_t pa, uint32_t value) { if (dma(pa) && io.r.ok) io.wr(pa, value); }
        } replay{run};
        cursor::program(replay, ctl, {}, true, target, defaults);
        return run.r.ok && matches([&](uint64_t pa) { return run.control(pa); });
    }
};
} // namespace sm8750dpu::coldCursor
