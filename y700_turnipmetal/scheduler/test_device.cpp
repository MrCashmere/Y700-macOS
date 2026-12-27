// SPDX-License-Identifier: LicenseRef-MITNC-1.0
// The same tests exercise successive revisions without using a ring's private state.
#include "GpuRig.h"
#include "GpuFrame.h"
#include <string_view>
using Tags = std::vector<uint32_t>;
#include "test_submit.inc"
#if HOST_RINGS > 1
#include "test_rings.inc"
static_assert(A830Rings::Count == HOST_RINGS);
#endif

static_assert(sizeof(GpuFrame) == 56 && offsetof(GpuFrame, deadline) == 16 &&
              offsetof(GpuFrame, fence) == 40 && offsetof(GpuFrame, done) == 48);
static_assert(GpuMethodCount == 10 && GpuOpenType == 0x4133 && GpuMaxInput == 4096);
static_assert(sizeof(GpuIb) == 16 && GpuPageBytes == 16384 && sizeof(GpuInfo) == 72);

static void desktop() {
    Rig rig;
    Client app(rig, "WindowServer"), server(rig, "desktop", true);
    const auto appq = app.queue(), desk = server.queue();
    app.submit(appq.handle, {{app.ib(11)}});
    server.submit(desk.handle, {{server.ib(12)}});
    rig.run();
    CHECK((rig.ran == Tags{12, 11}));
    CHECK(app.slot(appq.value_slot) == 1 && server.slot(desk.value_slot) == 1);
}

static void shares() {
    Rig rig;
    Client app(rig), b(rig), c(rig);
    const auto one = app.queue(), two = app.queue(), three = app.queue();
    app.submit(one.handle, {{app.ib(1)}});
    app.submit(two.handle, {{app.ib(2)}});
    app.submit(three.handle, {{app.ib(3)}});
    CHECK(rig.onRing() == 2);  // one connection, one application ring of depth two
    b.submit(b.queue().handle, {{b.ib(4)}});
    c.submit(c.queue().handle, {{c.ib(5)}});
    rig.run();
    CHECK(rig.ran.size() == 5 && app.slot(three.value_slot) == 1);
}

static void exiting() {
    Rig rig;
    Client a(rig);
    rig.hang_at = 1;
    a.submit(a.queue().handle, {{a.ib(1)}});
    rig.run();
    a.quit();
    CHECK(!rig.pages_done);
    rig.device.tick();
    rig.settle();
    CHECK(!rig.ring_failures);
    rig.device.tick();
    rig.settle();
    CHECK(rig.ring_failures == 1);
    rig.recover(true);
    rig.run();
    CHECK(rig.pages_done == 1 && rig.ran.empty());
}

static void propagation(bool isolate) {
    Rig rig;
    Client app(rig);
    const auto bad = app.queue(), sibling = app.queue();
    const auto gate = app.event(), done = app.event();
    rig.hang_at = 1;
    app.submit(bad.handle, {{app.ib(1)}});
    app.submit(sibling.handle, {{app.ib(2)}, {}, {{gate.handle, 1}}});
    app.submit(bad.handle, {{app.ib(3)}, {}, {{gate.handle, 1}}, {{done.handle, 7}}});
    rig.run();
    rig.recover(true);
    rig.run();
    CHECK(app.slot(bad.fault_slot) == 2 && app.slot(bad.value_slot) == 2);
    CHECK(app.slot(done.value_slot) == 7 && rig.ran.empty());
    if (isolate) {
        CHECK(!app.slot(sibling.fault_slot) && !app.slot(sibling.value_slot));
        CHECK(!rig.device.signal(app.c, {gate.handle, 1}));
        rig.run();
        CHECK(rig.ran == Tags{2} && app.slot(sibling.value_slot) == 1);
    } else {
        CHECK(app.slot(sibling.fault_slot) == 1 && app.slot(sibling.value_slot) == 1);
    }
}

// Before the prior writer retires, a faulted subsequent writer must not
// make the image ready for display. Use two different connections.
static void predecessor() {
    Rig rig;
    Client app(rig), desktop(rig, "server", true);
    auto *image = Rig::surface(1, Page, {&app.task, &desktop.task});
    const auto a = app.import(1), b = desktop.import(1);
    const auto good = app.queue(), bad = desktop.queue();
    rig.settle();
    rig.hang_at = 1;
    desktop.submit(bad.handle, {{desktop.ib(1)}});
    app.submit(good.handle, {{app.ib(2)}, {{a.handle, GpuSurfaceWrite, 0}}});
    desktop.submit(bad.handle, {{desktop.ib(3)}, {{b.handle, GpuSurfaceWrite, 0}}});
    rig.run();
    CHECK(rig.ran.empty());
    rig.recover(true);
    CHECK(rig.step());
    rig.interrupt();
    GpuRun run{};
    CHECK(rig.device.waitSurface(image, a830Now(), &run) == kIOReturnTimeout);
    CHECK(app.slot(good.value_slot) == 1 && desktop.slot(bad.value_slot) == 1);
    rig.run();
    CHECK(!rig.device.waitSurface(image, a830Now(), &run) && run.done);
    CHECK(rig.ran == Tags{2} && desktop.slot(bad.fault_slot) == 2 && !app.slot(good.fault_slot));
}

static void budget() {
    constexpr uint64_t m = 1 << 20;
    {
        Rig rig(4*m, m);
        Client a(rig, "WindowServer"), s(rig, "s", true), t(rig, "t", true);
        GpuInfo info{};
        rig.device.info(a.c, &info);
        CHECK(info.budget_bytes == 2*m);
        rig.device.info(s.c, &info);
        CHECK(info.budget_bytes == 4*m);
        s.bo(m/4);
        t.bo(m/4);
        GpuBoCreated three{}, extra{};
        CHECK(!a.create(&three, {0, 3*m, GpuBoNew, 0}));
        if (three.handle) {
            CHECK(a.create(&extra, {0, Page, GpuBoNew, 0}) == kIOReturnNoResources && !extra.handle);
            t.quit();
            CHECK(a.create(&extra, {0, Page, GpuBoNew, 0}) == kIOReturnNoResources && !extra.handle);
            CHECK(!rig.device.closeHandle(a.c, three.handle));
            CHECK(!a.create(&extra, {0, 3*m, GpuBoNew, 0}));
        }
    }
    {
        Rig rig(4*m, m);
        Client app(rig), server(rig, "s", true);
        Rig::surface(1, m/2, {&server.task, &app.task});
        server.import(1);
        app.import(1);
        rig.settle();
        GpuBoCreated b{};
        CHECK(app.create(&b, {0, 3*m, GpuBoNew, 0}) == kIOReturnNoResources);
        CHECK(!app.create(&b, {0, 5*m/2, GpuBoNew, 0}));
    }
    for (uint64_t total : {m/2, m, 2*m, 2*m+1}) {
        Rig rig(total, m);
        Client app(rig);
        GpuInfo info{};
        rig.device.info(app.c, &info);
        CHECK(info.budget_bytes == (total > 2*m ? total-2*m : 0));
    }
    Rig rig(m, UINT64_MAX);
    Client app(rig);
    GpuInfo info{};
    rig.device.info(app.c, &info);
    GpuBoCreated b{};
    CHECK(!info.budget_bytes && app.create(&b, {0, Page, GpuBoNew, 0}) == kIOReturnNoResources);
}

// Compile the public two-surface entry itself with the real GpuDevice and waitSurface.
static GpuDevice *published;
static GpuDevice *GpuPublished() { return published; }
static unsigned votes;
static void adreno830_dcvs_frame(uint64_t since, uint64_t done, uint64_t wanted, uint64_t period) {
    CHECK(since <= done && wanted == 123 && period == 456);
    ++votes;
}
#include "frame.inc"

static void frame() {
    Rig rig;
    Client app(rig), server(rig, "s", true);
    const auto q = app.queue(), r = server.queue();
    auto *base = Rig::surface(1, Page, {&app.task});
    auto *overlay = Rig::surface(2, Page, {&server.task});
    const auto a = app.import(1), b = server.import(2);
    rig.settle();
    GpuFrame f{{base, overlay}, a830Now(), 123, 456, 0, 0};
    CHECK(sm8750_gpu_frame_wait(&f) == kIOReturnNotReady);
    published = &rig.device;
    app.submit(q.handle, {{app.ib(1)}, {{a.handle, GpuSurfaceWrite, 0}}});
    rig.run();
    server.submit(r.handle, {{server.ib(2)}, {{b.handle, GpuSurfaceWrite, 0}}});
    CHECK(sm8750_gpu_frame_wait(&f) == kIOReturnTimeout && !votes && f.done);
    const auto older = f.done;
    rig.run();
    CHECK(sm8750_gpu_frame_wait(&f) == kIOReturnSuccess && votes == 1 && f.done >= older);
    CHECK(f.fence == (HOST_RINGS == 1 ? 2u : 1u));
    f.wanted = 0;
    CHECK(!sm8750_gpu_frame_wait(&f) && votes == 1);
    app.submit(q.handle, {{app.ib(3)}, {{a.handle, GpuSurfaceWrite, 0}}});
    CHECK(sm8750_gpu_frame_wait(&f) == kIOReturnTimeout && !f.done);
    rig.device.lose();
    CHECK(sm8750_gpu_frame_wait(&f) == kIOReturnNotResponding);
    published = nullptr;
}

int main(int argc, char **argv) {
    if (argc != 2) return 2;
    const std::string_view name = argv[1];
    if (name == "desktop") desktop();
    else if (name == "shares") shares();
    else if (name == "exiting") exiting();
    else if (name == "isolate" || name == "legacy") propagation(name == "isolate");
    else if (name == "predecessor") predecessor();
    else if (name == "budget") budget();
    else if (name == "frame") frame();
    else if (name == "submit") transport::exercise(HOST_ISOLATE);
#if HOST_RINGS > 1
    else if (name == "layout") layout::verify();
    else if (name == "clocks") clockAndRestart();
    else if (name == "inflight") counters::inFlight();
#endif
#if HOST_RINGS == 4
    else if (name == "saturation") saturation();
#endif
    else return 2;
    a830HostShutdown();
    return failures ? 1 : 0;
}
