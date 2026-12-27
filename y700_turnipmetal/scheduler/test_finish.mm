// SPDX-License-Identifier: LicenseRef-MITNC-1.0
// Host receiver for the original Submitted::finish, with no accelerator or Metal device.
#import <Foundation/Foundation.h>
#include "gpu_abi.h"

@protocol AdrenoWork
- (void)finishWithError:(NSError *)error;
@end
@interface AdrenoCommandBuffer : NSObject <AdrenoWork>
@property(nonatomic) NSInteger result;
@end
@implementation AdrenoCommandBuffer
- (void)finishWithError:(NSError *)error { self.result = error.code; }
@end

// Local outcome tags, never passed to the ABI.
enum { MTLCommandBufferErrorInternal = 1, MTLCommandBufferErrorDeviceRemoved, Refused };
static NSError *commandBufferError(NSInteger code, NSString *message) {
    return [NSError errorWithDomain:message code:code userInfo:nil];
}
namespace kernel {
static const GpuPage *current;
static const GpuPage *page() { return current; }
#include "slot.inc"
}
namespace adreno {
struct Queue { GpuQueueCreated kernel; };
#include "queue.inc"
}
struct QueueTimeline {
    adreno::Queue *queue;
    uint64_t completed() const { return adreno::completed(queue); }
};
#include "finish.inc"

int finish(const GpuPage *page, GpuQueueCreated handle, uint64_t first, uint64_t value, bool refused) {
    @autoreleasepool {
        kernel::current = page;
        adreno::Queue queue{handle};
        AdrenoCommandBuffer *receiver = [AdrenoCommandBuffer new];
        receiver.result = -1;
        Submitted batch{first, value, receiver, refused ? commandBufferError(Refused, @"refused") : nil};
        batch.finish({&queue});
        kernel::current = nullptr;
        return int(receiver.result);
    }
}
