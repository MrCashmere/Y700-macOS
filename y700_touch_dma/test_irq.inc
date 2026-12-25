// SPDX-License-Identifier: BSD-2-Clause-Patent
// Exercise the staged waitWorker, serviceStep and report. Model the XNU
// deadline and one-bit GPIO latch separately from the generation counter.
namespace sm8750irq {
static uint32_t generation(const volatile uint32_t *word) { return *word; }
}
using event_t = uint32_t *;
constexpr unsigned THREAD_UNINT = 0, THREAD_AWAKENED = 1, THREAD_CONTINUE_NULL = 0;
constexpr unsigned TIMEOUT_URGENCY_SYS_NORMAL = 1, TIMEOUT_URGENCY_LEEWAY = 2;
static unsigned current_thread() { return 1; }
static void nanoseconds_to_absolutetime(uint64_t ns, uint64_t *out) { *out = ns; }
static struct {
    bool scheduled = false, blocked = false;
    uint64_t deadline = 0;
    uint32_t gen = 0;
    void (*onWait)() = nullptr;
} scheduler;
static void assert_wait_deadline_with_leeway(event_t event, unsigned, unsigned,
                                             uint64_t deadline, uint64_t) {
    assert(!scheduler.scheduled && event == &scheduler.gen);
    scheduler.scheduled = true;
    scheduler.deadline = deadline;
    if (scheduler.onWait) scheduler.onWait();
}
static void clear_wait(unsigned, unsigned) {
    assert(scheduler.scheduled);
    scheduler.scheduled = false;
}
static void thread_block(unsigned) {
    assert(scheduler.scheduled);
    scheduler.blocked = true;
    scheduler.scheduled = false;
}
#include "WaitWorker.inc"

static ErhaiTouchHID *waiting;
static bool slept(ErhaiTouchHID &d, unsigned deadline, void (*onWait)() = nullptr) {
    waiting = &d;
    scheduler = {};
    scheduler.onWait = onWait;
    d.waitWorker(&scheduler.gen, 0, deadline);
    assert(!scheduler.scheduled);
    waiting = nullptr;
    return scheduler.blocked;
}

static void burstStart(ErhaiTouchHID &d, unsigned count) {
    finger(d, 1, Down);
    memcpy(d.rapid[0], d.wire, sizeof(d.wire));
    finger(d, 1, Up);
    memcpy(d.rapid[1], d.wire, sizeof(d.wire));
    d.burst = count;
    memcpy(d.wire, d.rapid[count & 1], sizeof(d.wire));
    d.irqPin.pending = true;
}

static void irqTests() {
    assert(!y7_configure(nullptr, Y7_TAG));
    {
        ErhaiTouchHID d;
        d.irqPin.pending = d.irqPin.afterEmpty = true;
        const auto delay = d.serviceStep();
        assert(d.edges == 1 && d.irqPin.pending);
        // An edge arriving between the loop exit and re-arm is actionable.
        assert(!slept(d, delay));
    }
    for (unsigned mode = 0; mode < 3; ++mode) for (unsigned variant = 0; variant < 4; ++variant) {
        ErhaiTouchHID d;
        d.wide = variant & 1;
        d.penWanted = d.penApplied = (variant >> 1);
        const auto view = y7calibratedView({0,0,1920,1080,1080,270,1}, 1, 1);
        const auto keys = panelRequest(y7pack({380,476,1140,714}), 1, 0);
        assert(!y7_configure(&d, mode == 0 ? Y7_TAG : mode == 1 ? keys : view));
        const auto downs = tipDowns, ups = tipUps;
        burstStart(d, kMaxDrainFrames + 2);
        const auto delay = d.serviceStep();
        assert(d.edges == kMaxDrainFrames && d.irqPin.pending && !d.irqPin.armed);
        // A ninth DOWN followed by UP during a 2 ms wait can collapse into
        // the UP. Read the already-latched DOWN before that simulated wait.
        if (slept(d, delay)) {
            memcpy(d.wire, d.rapid[1], sizeof(d.wire));
            d.burst = 1;
        }
        d.serviceStep();
        assert(d.nativeRouter.downs == (mode == 1 ? 0 : 5) && d.nativeRouter.ups == d.nativeRouter.downs);
        assert(tipDowns - downs == (mode == 1 ? 5 : 0) && tipUps - ups == tipDowns - downs);
        assert(!y7_configure(&d, Y7_VIEW_CLEAR));
    }
    {
        // An edge between clearing and reading can expose the same latest
        // packet twice. Two confirmed latches still make only one DOWN.
        ErhaiTouchHID d;
        d.irqPin.pending = d.irqPin.afterClear = true;
        finger(d, 1, Down);
        d.serviceStep();
        assert(d.edges == 2 && d.irqPin.clears == 2 && d.nativeRouter.downs == 1);
        finger(d, 1, Up);
        d.frame();
        assert(d.nativeRouter.ups == 1 && d.irqPin.armed);
    }
    {
        ErhaiTouchHID d;
        burstStart(d, 4 * kMaxDrainFrames + 2);
        for (unsigned pass = 0; pass < 4; ++pass) {
            const auto delay = d.serviceStep();
            assert(d.edges == (pass + 1) * kMaxDrainFrames && d.edges == d.irqPin.clears);
            assert(delay == kDrainYieldMs && d.irqPin.pending && !d.irqPin.armed);
            assert(slept(d, delay) == bool(pass & 1));
        }
        assert(d.serviceStep() == kActiveIdleWaitMs && d.irqPin.armed);
        assert(d.nativeRouter.downs == 17 && d.nativeRouter.ups == 17);
    }
    // A masked line is not evidence that the hardware latch was consumed.
    // Probe edges at arm, inside assert_wait, and after a wake-only kick.
    for (unsigned timing = 0; timing < 3; ++timing) {
        ErhaiTouchHID d;
        d.irqPin.onArm = timing == 0;
        finger(d, 1, Down);
        const auto delay = d.serviceStep();
        assert(delay == kActiveIdleWaitMs && !d.edges && !d.irqPin.clears);
        if (timing == 0) {
            d.irqPin.mask();
            assert(!slept(d, delay));
        } else if (timing == 1) {
            assert(!slept(d, delay, [] {
                waiting->irqPin.pending = true;
                waiting->irqPin.mask();
            }));
        } else {
            assert(!slept(d, delay, [] { ++scheduler.gen; }));
            d.serviceStep();
            assert(!d.edges && !d.irqPin.clears);
            continue;
        }
        d.serviceStep();
        assert(d.irqPin.armed && d.irqPin.clears == 1 && d.edges == 1 && d.contactsDown);
        finger(d, 1, Up);
        d.frame();
        assert(d.nativeRouter.ups == 1 && d.nativeRouter.downs == 1);
    }
    {
        ErhaiTouchHID d;
        const auto delay = d.serviceStep();
        assert(slept(d, delay));
        assert(scheduler.deadline == mach_absolute_time() + kActiveIdleWaitMs * 1000000ULL);
        // Lose enable without a current latch as the wait is installed.
        // Cancel the idle timeout, then bound retries if it remains masked.
        assert(!slept(d, delay, [] { waiting->irqPin.mask(); }));
        assert(slept(d, delay));
        assert(scheduler.deadline == mach_absolute_time() + kFallbackPollMs * 1000000ULL);
        d.irqPin.enabled = false;
        assert(d.serviceStep() == kFallbackPollMs && !d.irqPin.armed && !d.edges);
    }
    for (unsigned stop = 0; stop <= 1; ++stop) {
        ErhaiTouchHID d;
        if (stop) d.stopAfter = 1;
        else d.sleepAfter = 1;
        burstStart(d, 10);
        const auto delay = d.serviceStep();
        assert(d.edges == 1 && d.irqPin.pending && !d.irqPin.armed);
        assert(!slept(d, delay));
        if (!stop) {
            assert(d.serviceStep() == kAsleepWaitMs && d.wakeState.asleep());
            assert(slept(d, kAsleepWaitMs) && d.edges == 1 && !d.irqPin.armed);
            d.asleep = false;
            assert(!slept(d, kAsleepWaitMs));
        } else d.cancelAllTouches();
    }
    {
        ErhaiTouchHID d;
        memset(d.wire, 0x77, 6);
        d.irqPin.pending = true;
        const auto delay = d.serviceStep();
        assert(delay == kDrainYieldMs && d.wakeState.forceReload);
        d.irqPin.pending = true; // not a license to drain during recovery
        assert(slept(d, delay));
        d.reloadOk = false;
        assert(d.serviceStep() == kAwakeCheckMs && slept(d, kAwakeCheckMs));
        assert(scheduler.deadline == mach_absolute_time() + kAwakeCheckMs * 1000000ULL);
        assert(d.edges == 1 && !d.irqPin.armed && d.irqPin.pending);
    }
    puts("PASS IRQ worker: late edges, masked latch, arm and wait races, bounded drain, sleep and reload");
}
