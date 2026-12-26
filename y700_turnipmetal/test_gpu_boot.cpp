// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include <cassert>
#include <cstdio>
#include <cstring>
#include <map>
#include <string>
#include "Adreno830Board.h"
#include "A830Suspend.h"

static std::map<std::string,uint32_t> args, calls;
static bool PE_parse_boot_argn(const char *key,uint32_t *out,size_t size) {
    assert(size==sizeof(*out));
    ++calls[key];
    auto p=args.find(key);
    if (p==args.end()) return false;
    *out=p->second;
    return true;
}
static unsigned runLevel=2;
static A830SuspendConfig gSuspendConfig;
static void gpuLine(const char *,...) {}
#include "Readers.inc"

int main() {
    Adreno830Board board{};
    configure(board);
    assert(!board.knobs.llcc && !board.knobs.ifpc && !board.render_reserve_mib);
    suspendConfigure(2);
    assert(!gSuspendConfig.enabled);
    args["sm8750-gpu-suspend"]=1;
    suspendConfigure(2);
    assert(gSuspendConfig.enabled && !gSuspendConfig.railVlvl);
    for (unsigned llcc : {0u,1u}) for (unsigned ifpc : {0u,1u}) {
        calls.clear();
        args={{"sm8750-gpu-llcc",llcc},{"sm8750-gpu-ifpc",ifpc},{"sm8750-gpu-mem-ws-reserve-mib",1536},
              {"sm8750-llcc-island",0},{"sm8750-gpu-suspend",1},{"sm8750-gpu-suspend-rails",0}};
        configure(board);
        assert(board.knobs.llcc==llcc && board.knobs.ifpc==ifpc && board.render_reserve_mib==1536);
        assert(island()==0);
        suspendConfigure(2);
        assert(gSuspendConfig.enabled && !gSuspendConfig.railVlvl);
        for (const auto &[key,value] : args) assert(calls[key]==1);
        suspendConfigure(1);
        assert(!gSuspendConfig.enabled);
        A830IdleConfig config{};
        adreno830_board_idle(&config);
        assert(config.idleMs==4000 && calls["sm8750-gpu-idle-ms"]==1);
        for (auto name : {"ygw","ygd","ygu","sm8750-gpu-user-vm","sm8750-gpu-mem","sm8750-gpu-idle","sm8750-gpu-idle-ddr",
                          "sm8750-gpu-wire-workers","sm8750-gpu-cohtest","pagani-gpu-llcc","pagani-gpu-ifpc"})
            assert(!calls.count(name));
    }
    args["sm8750-llcc-island"]=1;
    args["sm8750-gpu-suspend-rails"]=0x140;
    args["sm8750-gpu-mem-ws-reserve-mib"]=512;
    configure(board);
    suspendConfigure(2);
    assert(island()==1 && gSuspendConfig.railVlvl==0x140 && board.render_reserve_mib==512);
    A830IdleConfig idle{};
    args["sm8750-gpu-idle-ms"]=50;
    adreno830_board_idle(&idle);
    assert(idle.idleMs==100);
    args["sm8750-gpu-idle-ms"]=60001;
    adreno830_board_idle(&idle);
    assert(idle.idleMs==60000);
    std::puts("PASS v0.15 GPU boot argument lookups, prefix mapping, reserve, idle, island and suspend");
}
