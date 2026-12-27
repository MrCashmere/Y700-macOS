// SPDX-License-Identifier: LicenseRef-MITNC-1.0
// Execute the generated menu callbacks against an in-memory registry and deferred readback.
#import <Foundation/Foundation.h>
#import <IOKit/IOKitLib.h>
#include <assert.h>

static NSDictionary *registry;
static int writes, reads, releases, opens, requested, result;
static dispatch_block_t pending;

#define kIOMainPortDefault 0
#define IOServiceMatching(name) (name)
#define IOServiceGetMatchingService findTorch
#define IOObjectRelease releaseTorch
#define IORegistryEntryCreateCFProperty readProperty
#define IORegistryEntrySetCFProperties setProperties
static io_service_t findTorch(unsigned port, const char *name) {
    assert(!port && !strcmp(name, "Sm8750Torch"));
    if (!registry) return 0;
    ++opens;
    return 1;
}
static void releaseTorch(io_service_t s) { assert(s == 1 && opens > releases); ++releases; }
static CFTypeRef readProperty(io_service_t s, CFStringRef key, CFAllocatorRef a, int options) {
    assert(s == 1 && a == kCFAllocatorDefault && !options);
    ++reads;
    return CFBridgingRetain(registry[(__bridge NSString *)key]);
}
static int setProperties(io_service_t s, CFDictionaryRef properties) {
    NSDictionary *p = (__bridge NSDictionary *)properties;
    assert(s == 1 && p.count == 1 && p[@"sm8750-torch-set"]);
    requested = [p[@"sm8750-torch-set"] intValue];
    ++writes;
    return result;
}
static void deferRead(dispatch_time_t delay, dispatch_queue_t queue, dispatch_block_t block) {
    assert(!pending && delay == 250 * NSEC_PER_MSEC && queue == dispatch_get_main_queue());
    pending = block;
}
#define dispatch_time(now, delay) ((now) + (delay))
#define dispatch_after deferRead
#include "TorchIO.inc"

@interface Panel : NSObject {
@public
    BOOL available, lit;
    int current, updates;
}
@end
@implementation Panel
- (void)updateTorchAvailable:(BOOL)a lit:(BOOL)l milliamps:(int)ma {
    available = a;
    lit = l;
    current = ma;
    ++updates;
}
@end

@interface Menu : NSObject
@property(strong) Panel *popoverController;
@end
@implementation Menu
#include "TorchActions.inc"
@end

static NSDictionary *state(id lit, id ma) {
    return @{@"sm8750-torch": @2, @"sm8750-torch-lit": lit, @"sm8750-torch-ma": ma};
}
static void finish(NSDictionary *next) {
    registry = next;
    assert(pending);
    pending();
    pending = nil;
    assert(opens == releases);
}

int main(void) {
    @autoreleasepool {
        Menu *m = [Menu new];
        Panel *p = m.popoverController = [Panel new];
        registry = @{@"sm8750-torch": @2, @"sm8750-torch-ma": @200};
        [m toggleTorchFromMenu:nil];
        if (writes) {
            fprintf(stderr, "missing light state caused a %d mA request\n", requested);
            return 1;
        }
        registry = state(@NO, @0);
        reads = 0;
        [m refreshTorchState];
        assert(p->available && !p->lit && !p->current && reads == 3);
        // Rejected, then accepted but clamped, then switched off by the driver.
        result = 1;
        [m popoverRequestSetTorchMa:1000];
        assert(writes == 1 && requested == 1000 && reads == 3);
        if (p->updates != 1) {
            fprintf(stderr, "rejected request changed display to %d mA before readback\n", p->current);
            return 1;
        }
        finish(state(@NO, @0));
        assert(p->available && !p->lit && !p->current);
        result = 0;
        [m popoverRequestSetTorchMa:1000];
        assert(!p->lit && !p->current && reads == 6);
        finish(state(@YES, @400));
        assert(p->available && p->lit && p->current == 400);
        [m popoverRequestSetTorchMa:200];
        assert(requested == 200 && p->current == 400);
        finish(state(@NO, @0));
        assert(!p->lit && !p->current);
        [m toggleTorchFromMenu:nil];
        assert(requested == 500);
        finish(state(@YES, @500));
        [m toggleTorchFromMenu:nil];
        assert(requested == 0 && p->current == 500);
        finish(nil);
        assert(!p->available && !p->lit && !p->current && writes == 5);
        [m toggleTorchFromMenu:nil];
        assert(!pending && writes == 5);
        [m popoverRequestSetTorchMa:200];
        assert(!p->available && !p->lit && !p->current && writes == 5);
        finish(nil);
        for (NSDictionary *invalid in @[@{}, @{@"sm8750-torch": @2},
                @{@"sm8750-torch": @1, @"sm8750-torch-lit": @NO, @"sm8750-torch-ma": @0},
                @{@"sm8750-torch": @3, @"sm8750-torch-lit": @NO, @"sm8750-torch-ma": @0},
                @{@"sm8750-torch": @2.0, @"sm8750-torch-lit": @YES, @"sm8750-torch-ma": @200},
                @{@"sm8750-torch": @2, @"sm8750-torch-ma": @200},
                @{@"sm8750-torch": @2, @"sm8750-torch-lit": @YES},
                state(@1, @200), state(@YES, @200.5), state(@YES, @YES), state(@NO, @200), state(@YES, @0),
                state(@YES, @(-1)), state(@YES, @1001), state(@YES, @0x1000000c8LL)]) {
            registry = invalid;
            [m refreshTorchState];
            if (p->available || p->lit || p->current) {
                fprintf(stderr, "invalid readback displayed as %d mA: %s\n", p->current, invalid.description.UTF8String);
                return 1;
            }
            [m toggleTorchFromMenu:nil];
            assert(writes == 5 && !pending && opens == releases);
        }
        registry = state(@YES, @1000);
        [m refreshTorchState];
        assert(p->available && p->lit && p->current == 1000 && opens == releases);
        puts("PASS torch menu: rejected, queued, limited, off, unavailable, invalid, toggle and recovery");
    }
}
