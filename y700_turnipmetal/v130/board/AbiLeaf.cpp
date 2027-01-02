// SPDX-License-Identifier: LicenseRef-MITNC-1.1
// Freestanding, unlinked ABI3 object, not a board driver or installable.
#include <stddef.h>
#include "gpu_abi.h"
#include "FcGpuBudget.h"
static_assert(GpuAbiVersion==3 && GpuOpenType==0x41330003 && GpuMethodCount==12 && GpuMethodEventSignal==5 && GpuMethodSubmit==6);
static_assert(sizeof(GpuInfo)==72 && offsetof(GpuInfo,budget_bytes)%8==0 && sizeof(GpuBind)==32);
static_assert(sizeof(GpuEventCreate)==16 && offsetof(GpuEventCreate,port)==8 && offsetof(GpuEventCreate,zero)==12);
extern "C" bool fc130_gpu_budget_abi(uint64_t ram,uint32_t recommended,uint32_t cap,uint32_t reserve,uint32_t *out) {
    const auto b=fc120gpu::choose(ram,recommended,cap,reserve);
    if(!b.wiredMiB||!out)return false;
    *out=b.wiredMiB;return true;
}
