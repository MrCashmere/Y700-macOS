// SPDX-License-Identifier: BSD-2-Clause-Patent
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#include <cassert>
#include <initializer_list>
#include <cstdio>
namespace shader {
#include "Limits.inc"
}

namespace adreno {
struct Dispatch {
    uint32_t threadsPerThreadgroup[3], threadgroups[3], threadsPerGrid[3];
    uint64_t indirect;
};
}
struct Upkeep { void retain(id) { assert(false); } };
@interface AdrenoBuffer : NSObject {
@public
    uint64_t _address;
}
@end
@interface Owner : NSObject {
@public
    unsigned failed;
    Upkeep _upkeep;
}
@end
@implementation Owner
- (void)fail:(NSString *)message { assert(message.length); ++failed; }
@end
#include "DispatchCheck.inc"
@interface DispatchProbe : NSObject {
@public
    Owner *_owner;
    unsigned sent;
    adreno::Dispatch last;
}
@end
@implementation DispatchProbe
- (void)dispatch:(const adreno::Dispatch &)d indirect:(AdrenoBuffer *)b { ++sent; last = d; }
#include "Dispatch.inc"
@end

int main() {
    @autoreleasepool {
        DispatchProbe *p = [DispatchProbe new];
        p->_owner = [Owner new];
        [p dispatchThreadgroups:MTLSizeMake(65537, 3, 2) threadsPerThreadgroup:MTLSizeMake(256, 2, 2)];
        assert(p->sent == 1 && p->last.threadgroups[0] == 65537 && p->last.threadsPerThreadgroup[0] == 256);
        [p dispatchThreads:MTLSizeMake(65537, 3, 2) threadsPerThreadgroup:MTLSizeMake(64, 1, 1)];
        assert(p->sent == 2 && p->last.threadsPerGrid[0] == 65537);
        for (MTLSize size : {MTLSizeMake((1ull << 32) + 1, 1, 1), MTLSizeMake(32, 32, 2),
                             MTLSizeMake(0, 1, 1), MTLSizeMake(1, 0, 1), MTLSizeMake(1, 1, 0)}) {
            auto failed = p->_owner->failed;
            [p dispatchThreadgroups:MTLSizeMake(3, 1, 1) threadsPerThreadgroup:size];
            assert(p->_owner->failed == failed + 1 && p->sent == 2);
            [p dispatchThreads:MTLSizeMake(3, 1, 1) threadsPerThreadgroup:size];
            [p dispatchThreadgroupsWithIndirectBuffer:nil indirectBufferOffset:0 threadsPerThreadgroup:size];
            assert(p->_owner->failed == failed + 3 && p->sent == 2);
        }
        puts("PASS threadgroup checks before narrowing, grid division and indirect-buffer access");
    }
}
