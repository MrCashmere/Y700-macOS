// SPDX-License-Identifier: LicenseRef-MITNC-1.0
// Display I3 fixture. The gate and request layout come from the real driver.
static bool irqLive = true;
bool dpuVsyncFunction(const void *name, void *payload, IOReturn *result) {
    if (!name || !osSymbolIsEqualTo(name, kSm8750DpuVsyncFunction)) return false;
    auto *r = static_cast<Sm8750DpuVsyncRequest *>(payload);
    if (!r || r->size < sizeof(*r) || r->version != kSm8750DpuVsyncVersion) {
        *result = kIOReturnBadArgument;
        return true;
    }
    if (r->op == kSm8750DpuVsyncActivity) {
        requested = r->idleFrames;
        if (irqLive) gate.activity(requested ? requested : 600);
    } else if (r->op == kSm8750DpuVsyncDisable) {
        gate.disable();
    }
    r->active = gate.enabled;
    r->irqLive = irqLive;
    r->seq = 123;
    *result = 0;
    return true;
}
