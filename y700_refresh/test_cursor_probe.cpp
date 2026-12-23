// SPDX-License-Identifier: LicenseRef-MITNC-1.0
// Simulate the three forwarded calls. No device, WindowServer, or host sysctl access.
#include <cassert>
#include <cerrno>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>

struct sysctl_req { void *newptr; char line[256]; size_t length; };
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
static sysctl_oid *registered[2];
static unsigned entries;
static void sysctl_register_oid(sysctl_oid *oid) {
    assert(entries < 2);
    registered[entries++] = oid;
}
static int SYSCTL_OUT(sysctl_req *req, const char *line, size_t length) {
    assert(length <= sizeof req->line);
    req->length = length;
    memcpy(req->line, line, length);
    return 0;
}
#define Y700_CURSOR_HOST_TEST
#include "cursor_probe.cpp"

static SwapLayers layers{};
static BaseGeometry geometry{};
static Overlay glyph{};
static Rect rect{};
static Sm8750DpuFlipRequest request{};
static unsigned layerCalls, flipCalls;
static bool originalOK, expectedKeep, expectedBoot;

extern "C" void noteLayers(void *owner, const SwapLayers &s, uint32_t id) {
    assert(owner == &geometry && &s == &layers && id == layerCalls + 1);
    ++layerCalls;
}

extern "C" bool dpuFlip(void *owner, void *base, Sm8750DpuFlipRequest *r, bool complete,
                        const BaseGeometry *g, bool keep, void *cursor, const Overlay *o, const Rect *p) {
    ++flipCalls;
    assert(owner == &geometry && keep == expectedKeep && complete == !expectedBoot);
    assert(base == ((expectedBoot || keep) ? nullptr : &layers));
    assert(g == &geometry && cursor == &glyph && o == &glyph && p == &rect);
    assert(r == (originalOK ? &request : nullptr));
    return originalOK;
}

static void submit(uint32_t mask, bool show) {
    layers.mask = mask;
    layers.surface[1] = show ? &glyph : nullptr;
    auto before = layers;
    const unsigned next = layerCalls + 1;
    y700_cursor_layers(&geometry, layers, next);
    assert(layerCalls == next && !memcmp(&before, &layers, sizeof layers));
}

static void flip(uint32_t op, bool latched, bool ok, bool keep = false, bool boot = false) {
    originalOK = ok;
    expectedKeep = keep;
    expectedBoot = boot;
    request.cursor.op = op;
    request.latched = latched;
    request.result = kSm8750DpuFlipShown;
    auto before = request;
    const unsigned old = flipCalls;
    // An unsuccessful lookup cannot be assumed to have initialized the request.
    bool result = y700_cursor_flip(&geometry, boot || keep ? nullptr : &layers, ok ? &request : nullptr,
                                   !boot, &geometry, keep, &glyph, &glyph, &rect);
    assert(result == ok && flipCalls == old + 1 && !memcmp(&before, &request, sizeof request));
}

int main() {
    sysctl_oid original{};
    y700_cursor_register(&original);
    assert(entries == 2 && registered[0] == &original);
    auto *oid = registered[1];
    assert(oid->oid_parent == &sysctl__machdep_children && oid->oid_kind == 15);
    assert(!strcmp(oid->oid_name, "y700_cursor_path"));
    sysctl_req req{};
    req.newptr = &req;
    assert(oid->oid_handler(oid, nullptr, 0, &req) == EPERM && !req.length);
    req.newptr = nullptr;
    auto sample = [&](const char *expected) {
        assert(!oid->oid_handler(oid, nullptr, 0, &req));
        assert(req.length == strlen(expected) + 1 && !memcmp(req.line, expected, req.length));
    };
    submit(1, true);
    sample("layer 0 show 0 hide 0 dpu 0 shown 0 hidden 0 failed 0 latched 0 boot 0 bootfail 0");
    submit(3, true);
    submit(1, false);
    flip(kSm8750DpuCursorShow, true, true);
    flip(kSm8750DpuCursorShow, false, true, true);
    flip(kSm8750DpuCursorKeep, true, true);
    sample("layer 2 show 1 hide 0 dpu 2 shown 2 hidden 0 failed 0 latched 1 boot 0 bootfail 0");
    submit(2, false);
    flip(kSm8750DpuCursorHide, false, false, true);
    flip(kSm8750DpuCursorHide, false, false, false, true);
    sample("layer 1 show 1 hide 1 dpu 2 shown 2 hidden 0 failed 1 latched 1 boot 0 bootfail 1");
    flip(kSm8750DpuCursorHide, true, true, true);
    flip(kSm8750DpuCursorHide, false, true, false, true);
    sample("layer 1 show 1 hide 1 dpu 1 shown 2 hidden 2 failed 1 latched 2 boot 1 bootfail 1");
    swaps.show.set(UINT32_MAX);
    flips.shown.set(UINT32_MAX);
    sample("layer 1 show 4294967295 hide 1 dpu 1 shown 4294967295 hidden 2 failed 1 latched 2 boot 1 bootfail 1");
    puts("PASS layer mask, show/hide, refusal, cursor-only, fallback, read-only ABI and exact call forwarding");
}
