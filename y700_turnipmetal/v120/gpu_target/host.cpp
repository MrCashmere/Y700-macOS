// SPDX-License-Identifier: LicenseRef-MITNC-1.1
#include "gpu_abi.h"
#include "FcGpuBudget.h"
#include "FcObserve.h"
#include "Sm8750Gpu.h"                     // actual S120 capacity policy
#include <cassert>
#include <cstdio>
#include <cstring>
#include <limits>
#include <thread>
struct Board {uint32_t memory_mib=0,render_reserve_mib=0;};
struct GpuConnection {bool render_server;uint64_t bytes;GpuConnection *next;};
struct GpuDevice {
    struct Config {GpuInfo info{};uint64_t render_reserve=0;} config_{};
    GpuConnection *connections_=nullptr;
    uint64_t keptLocked() const;
    #include "info.inc"                    // actual G120 application's advertised budget
};
#include "kept.inc"                        // actual G120 reservation accounting
uint64_t max_mem;
uint32_t cap,reserve;
bool hasReserve;
uint32_t bootArg(const char *name,uint32_t fallback) {
    if(!strcmp(name,"sm8750-gpu-mem-cap-mib"))return cap;
    assert(!strcmp(name,"sm8750-gpu-mem-ws-reserve-mib"));return hasReserve?reserve:fallback;
}
void prior(Board *b) {
#include "prior.inc"
}
void candidate(Board *b) {
#include "candidate.inc"
}
int main() {
    using namespace fc120gpu;
    unsigned scenarios=0, oldDifferences=0;
    for(uint64_t physicalMiB:{0u, 12288u, 15144u, 16384u}) {
        max_mem=physicalMiB<<20;
        const uint32_t expected=physicalMiB==12288?9216:physicalMiB==15144?11264:physicalMiB==16384?12288:0;
        for(uint32_t limit:{0u,1u,3071u,3072u,3073u,4096u,9216u,12288u,12289u,UINT32_MAX})
        for(unsigned option:{0u,1u,2u,3u}) {
            cap=limit;hasReserve=option!=0;reserve=option==1?1536:option==2?1024:0;
            Board before,after;prior(&before);candidate(&after);
            const uint32_t n=cap?cap:expected;
            const bool valid=expected && n>3072 && n<=expected && (!hasReserve || reserve==1536);
            assert(after.memory_mib==(valid?n:0) && after.render_reserve_mib==(valid?1536u:0));
            oldDifferences+=before.memory_mib!=after.memory_mib || before.render_reserve_mib!=after.render_reserve_mib;
            if(valid) {
                GpuDevice d;GpuConnection application{false,0,nullptr}, ws2{true,64ull<<20,&application},
                    ws1{true,128ull<<20,&ws2};d.connections_=&ws1;
                d.config_.info.budget_bytes=uint64_t(after.memory_mib)<<20;
                d.config_.render_reserve=uint64_t(after.render_reserve_mib)<<20;
                GpuInfo a{},w{};d.info(&application,&a);d.info(&ws1,&w);
                assert(w.budget_bytes==(uint64_t(n)<<20) && a.budget_bytes==(uint64_t(n-3072)<<20));
                application.bytes=20ull<<30; assert(d.keptLocked()==(1344ull<<20));
                ws2.bytes=(1536ull-128)<<20;assert(!d.keptLocked());
                ws1.bytes+=1;assert(!d.keptLocked());ws1.render_server=false;
                assert(d.keptLocked()==(128ull<<20));
            }
            ++scenarios;
        }
    }
    std::printf("budget source cases=%u old_policy_differences=%u candidate_mismatches=0\n",scenarios,oldDifferences);
    unsigned traces=0;
    for(Phase phase:{Phase::BeforeCommit,Phase::AfterCommit,Phase::AfterReportedPresent})
    for(double sample:{0.,.125,-.125,std::numeric_limits<double>::quiet_NaN()})
    for(unsigned disposition:{0u,1u,2u,3u}) {
        Frame r{19,33,phase};r.commitReturned=true;r.completed=true;r.reportedPresent=sample;
        assert(r.observed()==(sample==.125));r.registered=phase!=Phase::AfterReportedPresent || r.observed();
        if(r.registered && disposition) {std::thread cb([&]{r.note(disposition==3?88:33);if(disposition==2)r.note(33);});cb.join();}
        assert(r.result()==(!r.registered?Callback::NotRegistered:disposition==0?Callback::Missing:
                             disposition==1?Callback::Once:disposition==2?Callback::Duplicate:Callback::WrongIdentity));++traces;
    }
    // The same drawable ID in later acquisition does not receive the previous callback.
    Frame late{7,66,Phase::AfterCommit},next{8,66,Phase::AfterCommit};
    late.registered=next.registered=true;late.note(66);
    assert(late.result()==Callback::Once && next.result()==Callback::Missing && late.sequence!=next.sequence);
    std::printf("presentation classifier cases=%u, independent scanout NOT OBSERVED\n",traces+1);
}
