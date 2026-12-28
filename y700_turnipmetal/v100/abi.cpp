// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "gpu_abi.h"
#include "kernel/GpuHardware.h"
#ifdef Y700_CHECK_SHADER_ABI
#include "shader_abi.h"
#endif
#include "ErhaiGpuInputs.h"
#include "StockFirmware.h"
#include <cstdio>
#include <cstddef>
static_assert(GpuAbiVersion == 2 && GpuOpenType == 0x41330002);
static_assert(GpuRings::Count == 4 && GpuMethodWindow==10 && GpuMethodWindowImage==11 && GpuMethodBind==12);
static_assert(sizeof(GpuBind)==32 && sizeof(GpuBindRange)==12 && offsetof(GpuInfo,cores)==52);
static_assert(SM8750_GPU_CHIP_ID==0x44050001u && SM8750_GPU_SOC_ID==639u);
#ifdef Y700_CHECK_SHADER_ABI
static_assert(shader::chipID == SM8750_GPU_CHIP_ID);
#endif
constexpr unsigned ids[]=SM8750_GPU_SOC_IDS;
static_assert(sizeof(ids)==sizeof(unsigned) && ids[0]==639);
static_assert(sizeof(kFiles)/sizeof(*kFiles)==4 && kFiles[3].length==12088);
static_assert(kFiles[3].digest[0]==0xfe && kFiles[3].digest[31]==0x47);
int main(){ std::puts("PASS paired v2 ABI, four-ring hardware contract and retained FC firmware/table identity"); }
