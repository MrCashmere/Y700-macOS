// SPDX-License-Identifier: LicenseRef-MITNC-1.0
// Host reference only. Never included in the device binaries.
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#include <cmath>
#include <initializer_list>
#include "nm_ycbcr_2p_metallib.h"
static void begin(const char *s){puts(s);}
[[noreturn]] static void fail(const char *s){fprintf(stderr,"%s\n",s);exit(1);}
static void check(bool ok,const char *s){if(!ok)fail(s);}
static id<MTLCommandBuffer> next(id<MTLCommandQueue> q){return [q commandBuffer];}
static void submit(id<MTLCommandBuffer> cb){
    [cb commit]; [cb waitUntilCompleted];
    check(!cb.error && cb.status==MTLCommandBufferStatusCompleted,"Metal command failed");
}
#include "color.inc"
int main() {
    @autoreleasepool {
        auto d=MTLCreateSystemDefaultDevice();
        check(d && [d.name containsString:@"Apple"],"No Apple GPU available");
        printf("Reference device: %s\n",d.name.UTF8String);
        color([d newCommandQueue]);
    }
}
