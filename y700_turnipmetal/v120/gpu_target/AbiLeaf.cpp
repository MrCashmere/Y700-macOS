// SPDX-License-Identifier: LicenseRef-MITNC-1.1
// Freestanding arm64e object; no frameworks, system calls, installation or board I/O.
#include "gpu_abi.h"
#include "FcGpuBudget.h"
#include <stddef.h>
static_assert(GpuAbiVersion==2 && GpuOpenType==0x41330002 && GpuMethodCount==13);
static_assert(sizeof(GpuInfo)==72 && offsetof(GpuInfo,budget_bytes)%8==0 && sizeof(GpuBind)==32);
extern "C" bool fc120_gpu_budget_abi(uint64_t ram, uint32_t recommended, uint32_t cap, uint32_t reserve,
                                     uint32_t *out) {
    auto b=fc120gpu::choose(ram,recommended,cap,reserve);
    if(!b.wiredMiB || !out)return false;
    *out=b.wiredMiB;return true;
}
