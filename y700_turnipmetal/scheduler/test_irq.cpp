// SPDX-License-Identifier: LicenseRef-MITNC-1.0
// Reuse the exact upstream CX test and its host-only platform stubs.
#define main upstreamCxTest
#include "cx-interrupt.cpp"
#undef main
#include "A830Fence.h"

int main(int argc, char **) {
    if (argc == 1) return upstreamCxTest();
    a830HostManualCalls(true);
    A830Irq irq;
    A830Fence fence;
    unsigned callbacks = 0;
    uint32_t memory[4]{}, status = A8XX_RBBM_INT_0_CP_SW;
    static uint32_t mask = 0;
    CHECK(!fence.start({memory, &irq, [](void *p) { ++*static_cast<unsigned *>(p); }, &callbacks}));
    A830IrqConfig config{};
    config.fence = &fence;
    config.gpu = {&status,
        [](void *p, uint32_t reg) {
            CHECK(reg == A830_GPU_REG_BYTE(A8XX_RBBM_INT_0_STATUS));
            return *static_cast<uint32_t *>(p);
        },
        [](void *p, uint32_t reg, uint32_t value) {
            if (reg == A830_GPU_REG_BYTE(A8XX_RBBM_INT_0_MASK)) { mask = value; return; }
            CHECK(reg == A830_GPU_REG_BYTE(A8XX_RBBM_INT_CLEAR_CMD));
            *static_cast<uint32_t *>(p) &= ~value;
        }};
    CHECK(!irq.start(config));
    irq.setGxOn(false);
    irq.primary();
    CHECK(status && !callbacks);
    irq.setGxOn(true);
    irq.primary();
    CHECK(callbacks == 1 && !status && !irq.stats().errors && !irq.stats().retire_calls);
    status = A8XX_RBBM_INT_0_CP_SW | A8XX_RBBM_INT_0_CP_CACHE_FLUSH_TS;
    irq.primary();
    CHECK(callbacks == 2 && !status && irq.stats().retire_calls == 1 && !irq.stats().errors);
    CHECK(!mask);
    status = A8XX_RBBM_INT_0_CP_SW | A8XX_RBBM_INT_0_CP_HW_ERROR;
    irq.primary();
    CHECK(callbacks == 3 && irq.stats().errors == 1 && irq.stats().error_bits == A8XX_RBBM_INT_0_CP_HW_ERROR);
    CHECK(mask == A830_INT_MASK_FENCE_ONLY && irq.stats().fault_calls == 1);
    a830HostShutdown();
    return 0;
}
