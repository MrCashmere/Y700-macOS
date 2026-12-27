// SPDX-License-Identifier: BSD-2-Clause-Patent
// IOMobileFramebufferGetDigitalOutMode, elden GopRefresh.h and NativeGopDisplay.cpp.
// Keep other blocks on the original IOMobileFramebufferLegacy implementation.
static constexpr unsigned kModeBlock = 0x41;
struct PanelModeBlock {
    uint32_t zero, color, timing, reserved[8];
};
static_assert(sizeof(PanelModeBlock) == 44);

IOReturn get_block_size(task *client, unsigned block, unsigned *size) override {
    if (block != kModeBlock)
        return IOMobileFramebufferLegacy::get_block_size(client, block, size);
    if (!size) return kIOReturnBadArgument;
    *size = sizeof(PanelModeBlock);
    return kIOReturnSuccess;
}

IOReturn get_block(task *client, unsigned block, unsigned offset, const unsigned long long *args,
                   unsigned count, unsigned char *out, unsigned long length) const override {
    if (block != kModeBlock)
        return IOMobileFramebufferLegacy::get_block(client, block, offset, args, count, out, length);
    if (!out || offset || length != sizeof(PanelModeBlock)) return kIOReturnBadArgument;
#ifdef Y700_TURNIP_DP
    const uint32_t timing = uint32_t(externalMode());
#else
    const uint32_t timing = y700_active_timing(this);
#endif
    if (!timing) return kIOReturnNotReady;
    const PanelModeBlock mode{0, kColorID, timing, {}};
    memcpy(out, &mode, sizeof mode);
    return kIOReturnSuccess;
}
