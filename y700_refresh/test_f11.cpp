// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include <cerrno>
#include <cstring>
#include <cstdint>
#include <initializer_list>
#include "gate.hpp"
#include "GopRefresh.h"
static VblankGate gate;
static uint32_t requested;
#include "mocks.inc"

static unsigned activity(unsigned frames = 0) {
    Sm8750DpuVsyncRequest r{sizeof(r), 1, kSm8750DpuVsyncActivity, frames};
    IOReturn result = -1;
    assert(y700_dpu_vsync_or_refresh(kSm8750DpuVsyncFunction, &r, &result));
    assert(result == 0 && r.seq == 123 && r.idleFrames == frames && r.irqLive == irqLive);
    return requested;
}

static void windows() {
    setup(OK);
    unsigned checks = 0;
    for (const auto &m : y700refresh::kModes) {
        const unsigned hz = m.hz, normal = (hz + 3) / 4, sparse = (hz + 7) / 8;
        gate = {};
        elapsed = 0;
        assert(!applyRefreshHz(hz) && !locks && activity() == 96);
        goprefresh::VblankPeriodTracker tracker{};
        const auto period = goprefresh::periodNs(hz);
        for (unsigned n = 1; n <= 96; ++n) {
            assert(gate.enabled);
            tracker.record(period * n, period);
            gate.onVsyncIrq();
        }
        assert(tracker.calibrated() && tracker.periodAbs == period && !gate.enabled);
        clearHistory();
        elapsed = 1000000;
        assert(activity() == normal);
        elapsed += 500000;
        assert(activity() == normal);
        elapsed += 10000000;
        assert(activity() == sparse);
        elapsed += 49999;
        assert(activity() == sparse);
        ++elapsed;
        assert(activity() == normal);
        for (unsigned gap = 0; gap <= 2 * hz; ++gap) {
            gate = {};
            assert(activity() == normal);
            for (unsigned i = 0; i < gap; ++i) if (gate.enabled) gate.onVsyncIrq();
            assert(gate.enabled == (gap < normal));
            activity();
            gate.beginFlip(normal);
            for (unsigned i = 0; i < 4; ++i) assert(!gate.onVsyncIrq() && gate.enabled);
            gate.endFlip();
            for (unsigned i = 1; i < normal; ++i) assert(!gate.onVsyncIrq());
            activity();
            assert(!gate.onVsyncIrq() && gate.enabled);
            ++checks;
        }
        assert(activity(900) == 900 && activity() == normal && gate.idleLeft == 900);
        Sm8750DpuVsyncRequest r{sizeof(r), 1, kSm8750DpuVsyncDisable};
        IOReturn status = -1;
        assert(y700_dpu_vsync_or_refresh(kSm8750DpuVsyncFunction, &r, &status) && !gate.enabled);
        r.op = kSm8750DpuVsyncRegister;
        r.callback = [](void *, uint64_t, uint64_t) {};
        assert(y700_dpu_vsync_or_refresh(kSm8750DpuVsyncFunction, &r, &status));
        assert(activity() == 96);
        irqLive = false;
        activity();
        irqLive = true;
        assert(activity() == 96);
    }
    printf("PASS I3 calibration, sparse windows, %u gaps, renewal, flip, disable, re-register, lost IRQ\n", checks);
}

#define Y700_COUNTS_HOST_TEST
static volatile bool gServing;
static volatile uint64_t gVsyncSeq = 121;
static unsigned char hw[0x99];
static uint64_t armcpu_spi_count(uint32_t id) {
    assert(id == 115 || id == 297 || id == 165);
    return id == 115 ? 124 : id == 297 ? 24 : 6;
}

struct sysctl_req { void *newptr; char line[160]; };
struct sysctl_oid {
    int *oid_parent;
    int oid_number, oid_kind;
    const char *oid_name;
    int (*oid_handler)(sysctl_oid *, void *, int, sysctl_req *);
    const char *oid_fmt, *oid_descr;
    int oid_version;
};
static int sysctl__machdep_children;
enum { OID_AUTO = -1, CTLTYPE_STRING = 1, CTLFLAG_RD = 2, CTLFLAG_LOCKED = 4,
       CTLFLAG_OID2 = 8, SYSCTL_OID_VERSION = 1 };
static sysctl_oid *oids[2];
static unsigned registered;
static void sysctl_register_oid(sysctl_oid *oid) { oids[registered++] = oid; }
#define SYSCTL_OUT(r,s,n) (memcpy((r)->line,(s),(n)),0)
#include "idle_counts.cpp"

int main() {
    windows();
    sysctl_oid original{};
    y700_register_idle_counts(&original);
    assert(registered == 2 && oids[1] == &original && oids[0]->oid_kind == 15);
    assert(!strcmp(oids[0]->oid_name, "sm8750_dpu_idle_counts"));
    sysctl_req req{};
    auto read = [&]() { return oids[0]->oid_handler(oids[0], nullptr, 0, &req); };
    assert(read() == ENODEV);
    gServing = true;
    req.newptr = &req;
    assert(read() == EPERM);
    req.newptr = nullptr;
    for (unsigned i = 0; i <= 3; ++i) {
        hw[0x98] = i & 1;
        hw[0x45] = i >> 1;
        assert(!read());
        assert(!strcmp(req.line, i == 3 ? "vsync 121 display 124 ufs 24 usb 6" :
                                         "vsync 121 display 0 ufs 24 usb 6"));
    }
    gVsyncSeq = UINT64_MAX;
    assert(!read() && !strcmp(req.line, "vsync 18446744073709551615 display 124 ufs 24 usb 6"));
    puts("PASS I3 sysctl order, read-only counters, detached IRQ and uint64 sequence");
}
