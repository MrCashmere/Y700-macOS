// SPDX-License-Identifier: LicenseRef-MITNC-1.0
// Internal NativeGopDisplay only. Observe layer submissions and completed
// driver calls without keeping positions, IOSurface identities or image data.
#include "../y700-macos/drivers/soc/display/NativeGopDisplay/GopCompose.h"
#include "../y700-macos/drivers/soc/display/Sm8750Dpu/Sm8750DpuFlipClient.h"
#ifndef Y700_CURSOR_HOST_TEST
#include <sys/errno.h>
#include <sys/sysctl.h>
#include <libkern/libkern.h>
SYSCTL_DECL(_machdep);
#endif

using namespace gopcompose;
static_assert(offsetof(SwapLayers, mask) == 32 && offsetof(SwapLayers, surface) == 40);
static_assert(sizeof(Sm8750DpuFlipRequest) == 216 && kSm8750DpuFlipVersion == 5);
static_assert(offsetof(Sm8750DpuFlipRequest, cursor) == 96 && offsetof(Sm8750DpuFlipRequest, latched) == 196);
static_assert(kSm8750DpuCursorKeep == 0 && kSm8750DpuCursorHide == 1 && kSm8750DpuCursorShow == 2);

extern "C" void noteLayers(void *, const SwapLayers &, uint32_t)
    asm("__ZN16NativeGopDisplay10noteLayersERKN10gopcompose10SwapLayersEj");
extern "C" bool dpuFlip(void *, void *, Sm8750DpuFlipRequest *, bool, const BaseGeometry *, bool,
                        void *, const Overlay *, const Rect *)
    asm("__ZN16NativeGopDisplay7dpuFlipEP9IOSurfaceP20Sm8750DpuFlipRequestbPKN10gopcompose12BaseGeometryEbS1_PKNS4_7OverlayEPKNS4_4RectE");

namespace {
// Work loop and copy thread write separate cache lines. The readout is a
// sample of independent counters, not a transaction across both threads.
struct Counter {
    uint32_t value;
    void bump() { __atomic_fetch_add(&value, 1u, __ATOMIC_RELAXED); }
    void set(uint32_t v) { __atomic_store_n(&value, v, __ATOMIC_RELAXED); }
    uint32_t get() const { return __atomic_load_n(&value, __ATOMIC_RELAXED); }
};
struct alignas(64) { Counter layer, show, hide; } swaps;
struct alignas(64) { Counter dpu, shown, hidden, failed, latched, boot, bootfail; } flips;
}

extern "C" void y700_cursor_layers(void *owner, const SwapLayers &swap, uint32_t id)
{
    // An omitted layer leaves the previous cursor state in place.
    if (swap.mask & 2u) {
        const bool present = swap.surface[1] != nullptr;
        (present ? swaps.show : swaps.hide).bump();
        swaps.layer.set(present ? 2 : 1);
    }
    noteLayers(owner, swap, id);
}

extern "C" bool y700_cursor_flip(void *owner, void *base, Sm8750DpuFlipRequest *request,
                                bool complete, const BaseGeometry *geometry, bool keepBase,
                                void *cursor, const Overlay *overlay, const Rect *onPanel)
{
    const bool ok = dpuFlip(owner, base, request, complete, geometry, keepBase, cursor, overlay, onPanel);
    const bool boot = !base && !keepBase;
    if (!ok) {
        // Service lookup can fail before the caller's output buffer is initialized.
        (boot ? flips.bootfail : flips.failed).bump();
        return false;
    }
    if (boot) flips.boot.bump();
    const uint32_t op = request->cursor.op;
    if (op == kSm8750DpuCursorShow || op == kSm8750DpuCursorHide) {
        (op == kSm8750DpuCursorShow ? flips.shown : flips.hidden).bump();
        if (request->latched) flips.latched.bump();
        flips.dpu.set(op);
    }
    return true;
}

namespace {
// Keep the existing module's vsnprintf dependency. Formatting runs only
// on an explicit sysctl read, never on the display or touch path.
int formatLine(char *line, size_t capacity, const char *format, ...)
{
    va_list args;
    va_start(args, format);
    int n = vsnprintf(line, capacity, format, args);
    va_end(args);
    return n;
}

int cursorRead(struct sysctl_oid *, void *, int, struct sysctl_req *req)
{
    if (req->newptr) return EPERM;
    char line[256];
    int n = formatLine(line, sizeof line,
        "layer %u show %u hide %u dpu %u shown %u hidden %u failed %u latched %u boot %u bootfail %u",
        swaps.layer.get(), swaps.show.get(), swaps.hide.get(), flips.dpu.get(), flips.shown.get(),
        flips.hidden.get(), flips.failed.get(), flips.latched.get(), flips.boot.get(), flips.bootfail.get());
    if (n < 0 || size_t(n) >= sizeof line) return EIO;
    return SYSCTL_OUT(req, line, size_t(n) + 1);
}
}

// Called once under the original gDisplayTraceRegistered guard.
extern "C" void y700_cursor_register(struct sysctl_oid *original)
{
    sysctl_register_oid(original);
    static struct sysctl_oid oid;
    oid.oid_parent = &sysctl__machdep_children;
    oid.oid_number = OID_AUTO;
    oid.oid_kind = int(CTLTYPE_STRING | CTLFLAG_RD | CTLFLAG_LOCKED | CTLFLAG_OID2);
    oid.oid_name = "y700_cursor_path";
    oid.oid_handler = cursorRead;
    oid.oid_fmt = "A";
    oid.oid_descr = "Internal display cursor layer and DPU requests (0 unknown, 1 hide, 2 show)";
    oid.oid_version = SYSCTL_OID_VERSION;
    sysctl_register_oid(&oid);
}
