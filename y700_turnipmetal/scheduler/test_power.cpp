// SPDX-License-Identifier: LicenseRef-MITNC-1.0
// Run the actual orchestrator's snapshot callback, including both FAR reads.
#include "A830PowerFakes.h"
#include <string_view>

struct TraceScope { explicit TraceScope(const char *) {} };
static unsigned pipes[2], banks, reports;
static bool accessible;
struct Board { uint8_t cb_gpu, cb_gmu; };
static constexpr Board fake{3, 7}; // deliberately synthetic selectors
struct Cp {
    IOReturn readPipe(uint8_t pipe, uint32_t reg, uint32_t *out) {
        CHECK(pipe == A8XX_PIPE_BR || pipe == A8XX_PIPE_BV);
        if (reg == A8XX_CP_HW_FAULT_STATUS_PIPE || reg == A8XX_CP_INTERRUPT_STATUS_PIPE ||
            reg == A8XX_CP_PIPE_STATUS_PIPE || reg == A8XX_CP_PROTECT_STATUS_PIPE)
            ++pipes[pipe-1];
        *out = reg + pipe;
        return kIOReturnSuccess;
    }
};
struct Smmu { unsigned contextOffset(uint8_t id) const { return unsigned(id) << 16; } };
static struct { Cp cp; Smmu smmu; const Board *board = &fake; } g830;

static uint32_t smmuRead(uint32_t address) {
    const unsigned offsets[]{A830_SMMU_CB_FSR, A830_SMMU_CB_FAR, A830_SMMU_CB_FAR_HI};
    const unsigned id = banks / 3 ? fake.cb_gmu : fake.cb_gpu;
    CHECK(address == g830.smmu.contextOffset(id) + offsets[banks % 3]);
    return ++banks;
}
static void adreno830_board_hang_snapshot(A830HangSnapshot *) { ++reports; }
#include "snapshot.inc"

static void snapshot(bool cx, bool gx, bool hook) {
    resetAll();
    accessible = cx;
    banks = reports = pipes[0] = pipes[1] = 0;
    auto ops = gRecoveryOps;
    ops.cxAccessible = [](void *) { return accessible; };
    ops.readPipe = hook ? ropReadPipe : nullptr;
    ops.snapshot = ropSnapshot;
    A830PowerState power;
    A830Recovery recovery;
    CHECK(!power.init({}, gIo, gPowerEnv, gPowerOps));
    CHECK(!recovery.init({}, gIo, gPowerEnv, gPowerOps, ops, &power));
    power.start(0, 0);
    gHw.at(A830PowerWinGmu, M(A8XX_GMUCX_GFX_PWR_CLK_STATUS)) = gx ? 0 : A8XX_GMUCX_GFX_PWR_CLK_STATUS_GX_OFF;
    A830HangSnapshot s{};
    recovery.capture(A830FaultHang, 0, &s);
    CHECK(s.cxOn == cx && s.gxOn == (cx && gx));
    CHECK(cx || gHw.log.empty());
    ops.snapshot(nullptr, &s);
    CHECK(reports == 1 && banks == (cx ? 6u : 0u));
    for (unsigned i = 0; i < 2; ++i) {
        CHECK(s.smmuFsr[i] == (cx ? i*3+1 : 0));
        CHECK(s.smmuFar[i] == (cx ? (uint64_t(i*3+3) << 32 | (i*3+2)) : 0));
        const bool read = cx && gx && hook;
        const auto value = [&](unsigned reg) { return read ? reg + i + 1 : 0; };
        CHECK(pipes[i] == (read ? 4u : 0u));
        CHECK(s.pipeHwFault[i] == value(A8XX_CP_HW_FAULT_STATUS_PIPE));
        CHECK(s.pipeIntStatus[i] == value(A8XX_CP_INTERRUPT_STATUS_PIPE));
        CHECK(s.pipeStatus[i] == value(A8XX_CP_PIPE_STATUS_PIPE));
        CHECK(s.pipeProtect[i] == value(A8XX_CP_PROTECT_STATUS_PIPE));
    }
}

// A probe needs acquire(), which the system suspend closes before it
// waits for in-flight work. Drive the real wait and watchdog on virtual time.
static void suspend(bool lateIrq, bool fail) {
    resetAll();
    A830PowerState power;
    A830Recovery recovery;
    A830PowerEnv env = gPowerEnv;
    std::function<void()> advance = [&] {
        CHECK(power.suspended() && power.inFlight() && !power.holders());
        const uint64_t begin = gEnv.now;
        if (lateIrq) {
            gOps.retired = gOps.lastSubmitted;
            power.noteRetired();
            return;
        }
        CHECK(!recovery.watchdogTick(begin));
        CHECK(power.acquire() == A830ReturnNotResponding && !power.holders());
        CHECK(!recovery.watchdogTick(begin + 9999999999ull));
        CHECK(recovery.watchdogTick(begin + 10000000000ull));
        gEnv.now = begin + 10000000000ull;
        CHECK(recovery.runPending() == (fail ? kIOReturnTimeout : kIOReturnSuccess));
        CHECK(gOps.blamed && recovery.lost() == fail);
    };
    env.context = &advance;
    env.waitEvent = [](void *ctx, const void *event, bool (*ready)(void *), void *arg, uint64_t deadline) {
        if (deadline) return envWaitEvent(ctx, event, ready, arg, deadline);
        CHECK(!ready(arg));
        (*static_cast<std::function<void()> *>(ctx))();
        CHECK(ready(arg));
    };
    CHECK(!power.init({}, gIo, env, gPowerOps));
    A830RecoveryConfig invalid;
    invalid.busyMs = invalid.stuckMs - 1;
    CHECK(recovery.init(invalid, gIo, env, gPowerOps, gRecoveryOps, &power) == kIOReturnBadArgument);
    CHECK(!recovery.init({}, gIo, env, gPowerOps, gRecoveryOps, &power));
    power.start(0, 0);
    gOps.lastSubmitted = 1;
    if (!lateIrq) gHw.at(A830PowerWinGpu, G(A8XX_RBBM_STATUS)) = A8XX_RBBM_STATUS_GPU_BUSY_IGN_AHB_CP;
    gOps.during = [](const std::string &op) {
        if (op == "cpStart") {
            gOps.retired = gOps.lastSubmitted;
            gHw.at(A830PowerWinGpu, G(A8XX_RBBM_STATUS)) = 0;
        }
    };
    if (fail) gOps.fail["cpStart"] = kIOReturnTimeout;
    CHECK(power.suspend(nullptr) == (fail ? A830ReturnNotResponding : kIOReturnSuccess));
    CHECK(power.suspended() == !fail && !gEnv.locked);
    CHECK(gOps.count("plan") == (lateIrq ? 0u : 1u));
    if (fail) {
        CHECK(power.phase() == A830PowerLost && gOps.gates.back() == A830GateLost);
    } else {
        CHECK(power.phase() == A830PowerSlumber && !power.cxOn());
        CHECK(!power.resume(true, nullptr) && power.phase() == A830PowerActive);
    }
}

int main(int argc, char **argv) {
    if (argc != 2) return 2;
    const std::string_view name = argv[1];
    if (name == "suspend") {
        suspend(true, false);
        suspend(false, false);
        suspend(false, true);
    }
    else if (name == "cx") snapshot(false, true, true);
    else if (name == "gx") snapshot(true, false, true);
    else if (name == "nohook") snapshot(true, true, false);
    else if (name == "both") snapshot(true, true, true);
    else return 2;
    return 0;
}
