#!/bin/bash
# SPDX-License-Identifier: LicenseRef-MITNC-1.0
# Build only the project's software XNU memory/SMMU/CP fixture.
set -eu
out="$1"
cd ../../y700-macos/drivers/soc/gpu/Sm8750Gpu/adreno830
mkdir -p "$out"/{IOKit,kern}
for h in IOKit/{IOTypes,IOReturn,IOBufferMemoryDescriptor,IOLib}.h kern/task.h; do
    echo '#include "XnuMemoryFixture.h"' > "$out/$h"
done
echo '#include "Adreno830HostClock.h"' > "$out/kern/clock.h"
for f in ../kits/{ArmSmmu4K/ArmSmmu4K{Context,Program,Live,Streams,,Paged},AdrenoPM4/AdrenoPM4}.c; do
    xcrun clang -std=c11 -c "$f" -o "$out/$(basename "$f").o"
done
# The upstream test fixture still passes two obsolete arguments.
sed -e 's/pdisable,false};/pdisable};/' -e 's/slot==0,large,slot/slot==0,slot/' \
  -e 's/client.attachTimer(\&timer);/client.attachTimer(\&timer); static NativeAdrenoStatus stats; client.attachStatus(\&stats);/' \
  tests/hostsim/host_gpu_service.cpp > "$out/service.cpp"
xcrun clang++ -std=c++23 -DADRENO830_HOST_TEST -DADRENO830_MACOS -I"$out" -Itests -I. -I../../../../common/include -I../kits/ArmSmmu4K -I../kits/AdrenoPM4 \
    NativeAdreno{Memory,SmmuMemory,Vm,Ring,Submit,UserClient,Timer,GmuContext,GmuMemory,GpuContext,SmmuContext}.cpp "$out/service.cpp" \
    "$out"/*.o -dynamiclib -o "$out/libwirefixture.dylib"
