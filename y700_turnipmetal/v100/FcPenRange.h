// SPDX-License-Identifier: BSD-2-Clause-Patent
// Loss-of-range policy based on OnePlus Pad 2 Pro macOS 1.0.0
// 4c19514fc7847b5dd0d81e6828c0347e28923fb3 drivers/board/erhai/touch/PenFrame.h.
// Copyright (c) 2026 Leo Zhang.
// Origin: https://github.com/lenzhang/UniXNU-xiaomipad8pro commit 751a0a12a6169c1af1d1d9f3e2b7ae2a8bd004cb
// FC keeps its own HID descriptor, codec, axes, scan modes and worker.
#pragma once
#include <stdint.h>
namespace erhaitouch::stylus {
constexpr uint32_t kFcPenGoneMs = 100;
struct FcPenRange {
    bool near = false;
    uint64_t lastMs = 0;
    void frame(uint64_t nowMs) { near = true; lastMs = nowMs; }
    void clear() { near = false; }
    bool expire(uint64_t nowMs) {
        if (!near) return false;
        // A clock discontinuity cannot imply a missing pen frame.
        if (nowMs < lastMs) { lastMs = nowMs; return false; }
        if (nowMs - lastMs < kFcPenGoneMs) return false;
        clear();
        return true;
    }
    uint32_t waitMs(uint64_t nowMs, uint32_t idleMs) const {
        if (!near) return idleMs;
        const uint64_t elapsed = nowMs < lastMs ? 0 : nowMs - lastMs;
        const uint64_t left = elapsed < kFcPenGoneMs ? kFcPenGoneMs - elapsed : 1;
        return left < idleMs ? uint32_t(left) : idleMs;
    }
};
}
