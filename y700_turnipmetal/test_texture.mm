// SPDX-License-Identifier: BSD-2-Clause-Patent
// Only the published properties are exercised. No device or command queue.
#import <Foundation/Foundation.h>
#import <Metal/MTLTexture.h>
#include <cassert>
#include <cstdio>

@interface UsageProbe : NSObject {
@public
    struct { MTLTextureUsage usage; } _shape;
}
- (MTLTextureUsage)usage;
- (BOOL)isFramebufferOnly;
@end
@implementation UsageProbe
#include "PublicUsage.inc"
@end

static void check(UsageProbe *p, NSUInteger mask) {
    p->_shape.usage=mask;
    const auto result=p.usage;
    assert(result==(mask ? mask : 0x17u));
    assert(p.isFramebufferOnly==(mask==MTLTextureUsageRenderTarget));
    assert(p->_shape.usage==mask);
    if (!mask) {
        assert(result & MTLTextureUsageShaderWrite);
        assert(result & MTLTextureUsageRenderTarget);
    }
}
int main() {
    @autoreleasepool {
        auto p=[UsageProbe new];
        for (NSUInteger i=0;i<=256;++i) check(p,i);
        const NSUInteger high[]={UINT32_MAX,1ull<<32,1ull<<60,1ull<<63,~0ul};
        for (NSUInteger n : high) check(p,n);
    }
    puts("PASS 262 public usage and framebufferOnly pairs, stored field unchanged");
}
