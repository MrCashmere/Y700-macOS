// SPDX-License-Identifier: LicenseRef-MITNC-1.1
// Additional target conformance cases. Requires real Apple frameworks.
// A CAMetalLayer-reported presentation time is NOT a physical scanout sensor.
#import "../Gpu.h"
#import <QuartzCore/CAMetalLayer.h>
#include "FcObserve.h"
#include <cstdio>
#include <memory>
#include <unistd.h>
#include <time.h>

namespace {
using namespace fc120gpu;
void waveform(Phase phase) {
    CAMetalLayer *layer=[CAMetalLayer layer]; layer.device=device;
    layer.drawableSize=CGSizeMake(64,64);
    constexpr unsigned frames=16, limitMs=1000;
    for(unsigned seq=0;seq<frames;seq++) @autoreleasepool {
        id<CAMetalDrawable> drawable=[layer nextDrawable];
        require(drawable!=nil,@"cannot acquire drawable at %u",seq);
        id<MTLCommandBuffer> cb=[queue commandBuffer];
        require(cb!=nil,@"cannot allocate command buffer");
        auto r=std::shared_ptr<Frame>(new Frame{seq,static_cast<uint64_t>(drawable.drawableID),phase});
        auto firstCallback=std::make_shared<std::atomic<uint64_t>>(0);
        uint64_t registerAt=0;
        double presentAtRegistration=0;
        void (^note)(id<MTLDrawable>)=^(id<MTLDrawable> d){
            uint64_t zero=0;
            firstCallback->compare_exchange_strong(zero,clock_gettime_nsec_np(CLOCK_UPTIME_RAW));
            r->note(d.drawableID);
        };
        auto listen=[&]{
            registerAt=clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
            presentAtRegistration=drawable.presentedTime;r->registered=true;
            [drawable addPresentedHandler:note];
        };
        [cb presentDrawable:drawable];
        if(phase==Phase::BeforeCommit)listen();
        const uint64_t begin=clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
        [cb commit]; r->commitReturned=true;
        const uint64_t end=clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
        if(phase==Phase::AfterCommit)listen();
        // Observe independently of the handler; hold only this frame's drawable.
        for(unsigned ms=0;ms<limitMs;ms++) {
            r->reportedPresent=drawable.presentedTime;
            if(r->observed())break;
            usleep(1000);
        }
        if(phase==Phase::AfterReportedPresent && r->observed()){
            listen();
        }
        for(unsigned ms=0;ms<limitMs && r->registered;ms++) {
            if(r->calls.load(std::memory_order_acquire) && cb.status>=MTLCommandBufferStatusCompleted)break;
            usleep(1000);
        }
        r->completed=(cb.status==MTLCommandBufferStatusCompleted);
        std::printf("fc-gpu-event seq=%u id=%llu phase=%u commit_returned=%d completed=%d "
                    "presented_time=%.9f registered=%d callbacks=%u wrong_id=%u "
                    "commit_begin_ns=%llu commit_end_ns=%llu register_ns=%llu first_callback_ns=%llu "
                    "presented_at_register=%.9f scanout=unobserved\n",
                    seq,(unsigned long long)r->drawable,(unsigned)phase,int(r->commitReturned),
                    int(r->completed),r->reportedPresent,int(r->registered),r->calls.load(),r->wrong.load(),
                    (unsigned long long)begin,(unsigned long long)end,(unsigned long long)registerAt,
                    (unsigned long long)firstCallback->load(),presentAtRegistration);
        require(r->completed,@"command failed or not complete within observation window: %@",cb.error);
        require(r->observed(),@"no independent layer presentation timestamp at frame %u",seq);
        if(phase!=Phase::AfterReportedPresent)
            expect(r->result()==Callback::Once,@"notification count/identity mismatch at %u",seq);
        // Late registration: characterize, do not invent a callback guarantee.
    }
}
}
CASE("fc.presentation.before-commit",90) {waveform(fc120gpu::Phase::BeforeCommit);}
CASE("fc.presentation.after-commit",90) {waveform(fc120gpu::Phase::AfterCommit);}
CASE("fc.presentation.after-observed-present",90) {waveform(fc120gpu::Phase::AfterReportedPresent);}
