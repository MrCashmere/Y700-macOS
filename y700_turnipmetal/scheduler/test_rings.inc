// SPDX-License-Identifier: LicenseRef-MITNC-1.0
// Only host doubles reach the rings. Walk the tables made by the actual
// context, independently of the CP model's convenient address mapping.
#include "A830Clock.h"
#include "A830Cp.h"
#include "A830SelfTest.h"

namespace layout {
static struct {
    NativeAdrenoGpuContext gpu_context;
    GpuMemory probe;
    GpuRange probe_range;
} g830;
#include "probe.inc"

static uint64_t upper;
static constexpr uint64_t address = 0x0000fffffffff000ull;
static uint64_t leaf(uint64_t iova) {
    uint64_t pte = g830.gpu_context.ttbr0();
    for (unsigned shift : {30, 21, 12}) {
        const auto *page = ram.at(pte & address);
        if (!page) return 0;
        std::memcpy(&pte, page + ((iova >> shift) & 511)*8, 8);
        if ((pte & 3) != 3) return 0;
    }
    return pte;
}

static void verify() {
    // Reuse GpuRig's simulated TLB interface and synthetic streams.
    Rig rig;
    auto programmer = rig.testProgrammer();
    programmer.program = [](void *, unsigned, const ArmSmmu4KContextImage *image, uint64_t guard,
                            NativeAdrenoSmmuProgramReport *report) {
        report->want = *image;
        report->context_offset = 0x20000; // GpuRig's simulated bank
        upper = guard & address;
        return kIOReturnSuccess;
    };
    NativeAdrenoGmuContextReport report{};
    auto &context = g830.gpu_context;
    CHECK(!context.bringUp({&programmer, 0, 1, 0, 1, 0, 1}, &report));
    CHECK(report.step == NativeAdrenoGpuContext::Ready && report.streams == 2);
    CHECK(upper && (leaf(0) & address) == upper && !leaf(GpuGmemIova));
    CHECK(ram.at(upper) && std::all_of(ram.at(upper), ram.at(upper) + Page, [](auto b) { return b == 0; }));
    NativeAdrenoGpuBuffer buffers[GpuBufferCount]{};
    CHECK(!context.buffers(buffers));
    auto &space = context.space();
    CHECK(space.rangeCount() == GpuBufferCount + 2);
    for (unsigned i = 0; i < GpuBufferCount; ++i) {
        const auto &b = buffers[i];
        CHECK(b.bytes && b.iova >= GpuNullBytes && b.iova + b.bytes <= GpuGmemIova);
        CHECK(!space.readable(1, b.iova, 4));
        const bool record = i >= GpuBufferRecord;
        const bool ring = unsigned(i - GpuBufferRing) < A830Rings::Count;
        const bool code = i == GpuBufferSqe || i == GpuBufferAqe;
        const bool readonly = code || ring || i == GpuBufferSmmuInfo || i == GpuBufferPostamble;
        if (record) CHECK(b.bytes == A830_PREEMPT_RECORD_BYTES);
        uint64_t prior = 0;
        for (uint64_t off = 0; off < b.bytes; off += Page) {
            const auto entry = leaf(b.iova + off);
            CHECK((entry & 3) == 3 && bool(entry & 64) == code && bool(entry & 128) == readonly);
            CHECK(((entry >> 53) & 3) == (code ? 0u : 3u));
            CHECK(ram.at(entry & address) == static_cast<volatile uint8_t *>(b.cpu) + off);
            if (off && record) CHECK((entry & address) != prior + Page);
            prior = entry & address;
        }
    }
    GpuRange collision{};
    CHECK(space.reserveAt(&collision, buffers[GpuBufferMemptrs].iova, Page) == kIOReturnBusy);
    A830SelfTestPage probe{};
    CHECK(!probeAllocate(nullptr, &probe));
    CHECK(!probeMap(nullptr, &probe, A830SelfTestMapCoherentRw));
    CHECK(leaf(probe.iova) && probe.iova != buffers[GpuBufferMemptrs].iova);
    probeUnmap(nullptr, &probe);
    probeRelease(nullptr, &probe);
    CHECK(!space.dead() && !leaf(probe.iova));
}
} // namespace layout

static void startRing(Rig &rig) {
    // Keep all addresses from the attached rings. A mix of the two sets
    // of RPTR shadows must be rejected before any simulated register write.
    using Registers = std::map<uint32_t, uint32_t>;
    Registers regs;
    A830CpIo io{&regs,
        [](void *p, uint32_t reg, uint32_t value) { (*static_cast<Registers *>(p))[reg] = value; return 0; },
        [](void *p, uint32_t reg, uint32_t *value) { *value = (*static_cast<Registers *>(p))[reg]; return 0; },
        [](void *) { return 0; }, [](void *, uint32_t) {}, nullptr, [](void *) { return a830Now()/1000; },
        nullptr, nullptr};
    A830Cp cp;
    auto &ring = rig.rings[0];
    CHECK(!cp.attach(&io, &ring));
    CHECK(cp.startRing(ring.ringIova(), ring.ringBytes(), rig.rings[1].memptrsIova()) == kIOReturnBadArgument);
    CHECK(regs.empty());
    rig.rings.restart();
    CHECK(!cp.startRing(ring.ringIova(), ring.ringBytes(), ring.memptrsIova()));
    const auto read = [&](uint32_t reg) { return uint64_t(regs.at(reg+1)) << 32 | regs.at(reg); };
    CHECK(read(ring.regs().rptr_addr) == ring.memptrsIova() + A830_MEMPTRS_RPTR);
    CHECK(read(ring.regs().bv_rptr_addr) == ring.memptrsIova() + A830_MEMPTRS_BV_RPTR);
    CHECK(read(ring.regs().base) == ring.ringIova() && regs.at(ring.regs().cntl) == A830_CP_RB_CNTL_VALUE);
    rig.restart();
}

static void clockAndRestart() {
    Rig rig;
    startRing(rig);
    Client app(rig);
    auto &ring = rig.rings[0];
    const uint64_t iova = app.bo().iova;
    auto *slot = reinterpret_cast<volatile uint64_t *>(rig.cpu(iova, true));
    A830ClockPair pair{};
    auto now = [&] { rig.step(); return a830Now(); };
    CHECK(!a830PairClocks(ring, slot, iova, 1000000000, now, &pair));
    const auto *words = reinterpret_cast<uint32_t *>(rig.cpu(ring.ringIova()));
    const auto end = ring.writeIndex();
    CHECK(end >= 7 && words[end-7] == transport::pm4_pkt7_hdr(A8XX_PM4_CP_THREAD_CONTROL, 1) &&
          words[end-6] == A8XX_CP_THREAD_BOTH &&
          words[end-5] == transport::pm4_pkt7_hdr(A8XX_PM4_CP_CONTEXT_SWITCH_YIELD, 4));
    app.submit(app.queue().handle, {{app.ib(7)}});
    rig.run();
    CHECK(rig.ran == Tags{7} && rig.rings.current() != 0);
    rig.recover(false);
    CHECK(rig.rings.current() == 0);
    for (unsigned i = 0; i < A830Rings::Count; ++i) {
        const auto &r = rig.rings[i];
        CHECK(r.lastSubmitted() == r.completed() && r.memptrs()[3] == r.completed());
    }
}

#include "A830PowerState.h"
namespace counters {
#define g830 (*Rig::current())
#include "counters.inc"
#undef g830

static void inFlight() {
    Rig rig;
    Client app(rig);
    A830PowerState power;
    A830PowerOps ops{};
    ops.lastSubmitted = opLastSubmitted;
    ops.retired = opRetired;
    // P0. No MMIO, wait or mutex operation is valid for the counter query.
    A830PowerIo io{nullptr, [](void *, uint8_t, uint32_t) -> uint32_t { std::abort(); },
                   [](void *, uint8_t, uint32_t, uint32_t) { std::abort(); }, [](void *) { std::abort(); }};
    A830PowerEnv env{};
    env.nowNs = [](void *) { return a830Now(); };
    env.lock = env.unlock = [](void *) { std::abort(); };
    env.sleepUs = env.delayUs = [](void *, uint32_t) { std::abort(); };
    CHECK(!power.init({}, io, env, ops));
    power.start(0, 0);
    CHECK(!power.inFlight());
    rig.slow_switch = true;
    const auto q = app.queue();
    const uint64_t limit = HOST_RINGS == 4 ? 5000000000ull : 10000000000ull;
    const auto before = a830Now();
    app.submit(q.handle, {{app.ib(8)}});
    const auto after = a830Now();
    CHECK(!rig.step() && power.inFlight() && power.submittedSeqno() - power.retiredSeqno() == 2);
    CHECK(!rig.rings.overdue(before-1) && !rig.rings.overdue(before+limit-1) && rig.rings.overdue(after+limit));
    app.submit(q.handle, {{app.ib(9)}});
    CHECK(power.submittedSeqno() - power.retiredSeqno() == 3 && !app.slot(q.value_slot));
    rig.slow_switch = false;
    rig.run();
    CHECK((rig.ran == Tags{8, 9}) && !power.inFlight() && !rig.rings.overdue(after+limit));
}
} // namespace counters

#if HOST_RINGS == 4
static void saturation() {
    Rig rig;
    Client a(rig), b(rig), c(rig), waiting(rig), server(rig, "server", true);
    const auto q = waiting.queue();
    rig.lasts[1] = rig.lasts[2] = rig.lasts[3] = UINT64_MAX;
    a.submit(a.queue().handle, {{a.ib(1)}});
    b.submit(b.queue().handle, {{b.ib(2)}});
    c.submit(c.queue().handle, {{c.ib(3)}});
    waiting.submit(q.handle, {{waiting.ib(4)}});
    server.submit(server.queue().handle, {{server.ib(5)}});
    rig.work(12 * A830Rings::AheadNs);
    CHECK(rig.onRing() == 3 && rig.changes >= 4 && rig.ran == Tags{5} && !waiting.slot(q.value_slot));
    rig.lasts.clear();
    rig.work();
    CHECK(!rig.onRing() && waiting.slot(q.value_slot) == 1 && rig.ran.size() == 5);
    CHECK(std::count(rig.ran.begin(), rig.ran.end(), 4u) == 1);

    // The exit rule requires a single remaining head. Document the case
    // where two departed clients still have unfinished work on two rings.
    rig.lasts[6] = rig.lasts[7] = UINT64_MAX;
    a.submit(a.queue().handle, {{a.ib(6)}});
    b.submit(b.queue().handle, {{b.ib(7)}});
    CHECK(!rig.step() && rig.onRing() == 2);
    a.quit();
    b.quit();
    for (int n = 0; n < 3; ++n) { rig.device.tick(); rig.settle(); }
    CHECK(!rig.ring_failures && rig.onRing() == 2);
    std::puts("LIMIT: no exit recovery with two occupied rings after three ticks");
    rig.lasts.clear();
    rig.work();
    CHECK(!rig.onRing() && rig.pages_done == 2);
}
#endif
