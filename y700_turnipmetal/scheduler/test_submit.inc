// SPDX-License-Identifier: LicenseRef-MITNC-1.0
// Exercise the driver's actual batch splitter and serializer. Only the Tu object
// holders and kernel transport are doubles. The receiving device is the real core.
#include "AdrenoPM4.h"
#include <span>

int finish(const GpuPage *, GpuQueueCreated, uint64_t first, uint64_t last, bool refused = false);

namespace transport {
struct Bo { void *map; uint64_t iova; };
struct tu_cs_entry { Bo *bo; unsigned offset, size; };
struct tu_queue { void *device; };
struct tu_darwin_queue {
    tu_queue tu{};
    GpuQueueCreated kernel;
    std::span<const GpuSurfaceUse> surfaces;
    std::span<const GpuPoint> waits, signals;
    uint64_t value;
};
static_assert(offsetof(tu_darwin_queue, tu) == 0);
#define container_of(p, type, field) reinterpret_cast<type *>(p)
enum VkResult { VK_SUCCESS, VK_ERROR_DEVICE_LOST, VK_ERROR_UNKNOWN };
static VkResult vk_errorf(void *, VkResult error, const char *, ...) { return error; }
using kern_return_t = int;
constexpr unsigned CP_THREAD_CONTROL = A8XX_PM4_CP_THREAD_CONTROL;
static uint32_t pm4_pkt7_hdr(unsigned op, unsigned count) {
    uint32_t header = 0;
    CHECK(AdrenoPM4Type7(op, count, &header) == AdrenoPM4Success);
    return header;
}

namespace kernel {
static Client *client;
static std::vector<GpuSubmit> jobs;
static kern_return_t call(GpuMethod method, const char *message, size_t bytes, GpuSubmitted *done, size_t size) {
    CHECK(method == GpuMethodSubmit && size == sizeof(*done) && bytes <= GpuMaxInput);
    GpuSubmit head{};
    std::memcpy(&head, message, sizeof head);
    jobs.push_back(head);
    for (unsigned i = 0; i < head.ibs; ++i) {
        GpuIb ib{};
        std::memcpy(&ib, message + sizeof head + i*sizeof ib, sizeof ib);
#if HOST_FLAGS
        CHECK(ib.flags == (i ? 0u : unsigned(GpuIbBegins)));
#else
        CHECK(!ib.zero);
#endif
    }
    return client->rig.device.submit(client->c, message, bytes, &done->value);
}
}
#include "submit.inc"
#undef container_of

static void exercise(bool isolate) {
    Rig rig;
    Client app(rig);
    kernel::client = &app;
    const auto q = app.queue(), sibling = app.queue();
    const auto gate = app.event(), done = app.event();
    auto invalid = app.ib(9);
    for (uint32_t tail : {1u, 2u, UINT32_MAX}) {
#if HOST_FLAGS
        static_assert(GpuIbBegins == 1 && offsetof(GpuIb, flags) == 12);
        if (tail == GpuIbBegins) continue; // positive case below, from the producer
        invalid.flags = tail;
#else
        static_assert(offsetof(GpuIb, zero) == 12);
        invalid.zero = tail;
#endif
        uint64_t value = 0;
        CHECK(app.submit(q.handle, {{invalid}}, &value) == kIOReturnBadArgument && !value && !rig.onRing());
    }
    const GpuPoint wait{gate.handle, 1}, signal{done.handle, 1};
    tu_darwin_queue queue{{}, q, {}, {&wait, 1}, {&signal, 1}, 0};
    const auto memory = app.bo();
    auto *words = reinterpret_cast<uint32_t *>(memory.cpu);
    words[0] = pm4_pkt7_hdr(CP_THREAD_CONTROL, 1);
    words[1] = 0x80000000u | 7; // continuation tag for the CP model
    Bo bo{words, memory.iova};
    auto submit = [&](std::initializer_list<unsigned> lengths) {
        auto *streams = submit_create(nullptr);
        for (unsigned n : lengths) {
            std::vector<tu_cs_entry> entries(n, {&bo, 4, 4});
            entries.front().offset = 0;
            submit_add_entries(nullptr, streams, entries.data(), n);
        }
        auto result = queue_submit(&queue.tu, streams, nullptr, 0, nullptr, 0, nullptr);
        submit_finish(nullptr, streams);
        return result;
    };
    CHECK(submit({jobRoom + 1}) == VK_ERROR_UNKNOWN && kernel::jobs.empty());
    CHECK(submit({jobRoom - 3, 2}) == VK_SUCCESS && queue.value == 2);
    const auto &jobs = kernel::jobs;
    CHECK(jobs.size() == 2 && jobs[0].ibs == jobRoom-3 && jobs[1].ibs == 2 &&
          jobs[0].waits == 1 && !jobs[0].signals && !jobs[1].waits && jobs[1].signals == 1);
    rig.run();
    CHECK(rig.ran.empty() && !app.slot(done.value_slot));
    CHECK(!rig.device.signal(app.c, wait));
    rig.run();
    CHECK(rig.ran.size() == jobRoom-1 && app.slot(done.value_slot) == 1);
    CHECK(finish(app.page, q, 1, 2) == 0);

    rig.hang_at = words[0];
    queue.waits = queue.signals = {};
    CHECK(submit({jobRoom-1, 2}) == VK_SUCCESS && queue.value == 4);
    app.submit(sibling.handle, {{app.ib(13)}});
    rig.run();
    rig.recover(true);
    rig.run();
    CHECK(app.slot(q.value_slot) == 4 && app.slot(q.fault_slot) == 4);
    CHECK(finish(app.page, q, 3, 4) == 1 && finish(app.page, q, 1, 2) == 0);
    CHECK(finish(app.page, sibling, 1, 1) == (isolate ? 0 : 1));
    CHECK(finish(app.page, q, 5, 5, true) == 3);
    // The page only exposes the newest failure. An older, separately
    // retired range can miss it. This is a limitation of the wire format.
    CHECK(finish(app.page, q, 3, 3) == 0);
    std::puts("LIMIT: last fault 4 leaves [3,3] without an error");
    rig.device.lose();
    CHECK(finish(app.page, q, 5, 5) == 2);
    kernel::client = nullptr;
}
}
