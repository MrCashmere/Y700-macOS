// SPDX-License-Identifier: LicenseRef-MITNC-1.0
// The actual AppKit view tree, with only the status button's display geometry substituted.
#import "StatusPopoverView.h"
#include <assert.h>

@interface ErhaiStatusPopoverController (Fit)
- (void)y700FitBelow:(NSView *)button;
@end

@interface Anchor : NSObject
@property NSRect visibleFrame;
@property NSRect bounds;
@property CGFloat bottom;
@end
@implementation Anchor
- (id)window { return self; }
- (id)screen { return self; }
- (NSRect)convertRect:(NSRect)r toView:(NSView *)view { assert(!view); return r; }
- (NSRect)convertRectToScreen:(NSRect)r { r.origin.y += _bottom; return r; }
@end

static void check(NSView *container, CGFloat top, CGFloat available, BOOL checkStart) {
    NSScrollView *scroll = nil;
    for (NSView *v in container.subviews)
        if ([v isKindOfClass:NSScrollView.class]) scroll = (NSScrollView *)v;
    assert(scroll && scroll.documentView && scroll.documentView.isFlipped);
    assert(NSMinY(scroll.frame) == top && NSMaxY(scroll.frame) <= available);
    if (checkStart) assert(NSMinY(scroll.documentVisibleRect) == 0);
    assert(NSWidth(scroll.documentView.frame) == NSWidth(container.bounds));
    NSView *active = nil;
    for (NSView *group in [scroll.documentView subviews])
        if (!group.hidden) { assert(!active); active = group; }
    assert(active && NSMinY(active.frame) == 0);
    NSView *last = nil;
    for (NSView *card in active.subviews)
        if (!card.hidden && (!last || NSMaxY(card.frame) > NSMaxY(last.frame))) last = card;
    assert(last);
    [active scrollRectToVisible:last.frame];
    assert(NSMaxY(scroll.documentVisibleRect) >= NSMaxY(last.frame));
    assert(NSMinY(scroll.documentVisibleRect) >= 0);
    if (NSHeight(scroll.documentView.bounds) > NSHeight(scroll.bounds) + 12)
        assert(NSMinY(scroll.documentVisibleRect) > 0);
    assert(NSMaxY(container.subviews.firstObject.frame) <= top);
}

int main(void) {
    @autoreleasepool {
        ErhaiStatusPrefs prefs = {0};
        prefs.showPanelCompute = prefs.showPanelNetwork = prefs.showPanelPower = YES;
        prefs.showPanelBootSwitch = prefs.expandAllDetails = YES;
        ErhaiStatusPopoverController *ctrl = [[ErhaiStatusPopoverController alloc]
            initWithAppVersion:@"0.17.0" macOSLabel:@"host" commitShort:nil prefs:prefs];
        NSView *container = ctrl.view.subviews.firstObject;
        [ctrl updateBootSwitchHaveLinux:YES haveAndroid:YES pendingNext:@"linux"];
        [ctrl updateTorchAvailable:YES lit:NO milliamps:0];
        const NSSize original = ctrl.preferredContentSize;
        assert(original.height > 648);
        Anchor *anchor = [Anchor new];
        for (int y = -1080; y <= 1080; y += 1080) {
            for (int height = 320; height <= 1080; height += 40) {
                anchor.visibleFrame = NSMakeRect(-1920, y, 1920, height);
                anchor.bottom = y + height + 24;
                [ctrl y700FitBelow:(NSView *)anchor];
                assert(ctrl.preferredContentSize.height == MIN(original.height, height));
                assert(ctrl.preferredContentSize.width == original.width);
                check(container, 60, height, NO);
                ctrl.customizeMode = YES;
                assert(ctrl.preferredContentSize.height == MIN(426, height));
                check(container, 60, height, YES);
                ctrl.customizeMode = NO;
                ctrl.expandAllDetails = NO;
                assert(ctrl.preferredContentSize.height < original.height);
                check(container, 60, height, YES);
                ctrl.expandAllDetails = YES;
            }
        }
        anchor.visibleFrame = NSMakeRect(1920, -100, 1440, 900);
        anchor.bottom = 548;
        [ctrl y700FitBelow:(NSView *)anchor];
        assert(ctrl.preferredContentSize.height == 648);
        check(container, 60, 648, NO);
        [ctrl updateTorchAvailable:NO lit:NO milliamps:0];
        check(container, 60, 648, NO);
        anchor.bottom = 1060;
        anchor.visibleFrame = NSMakeRect(0, 0, 1920, 1040);
        [ctrl updateTorchAvailable:YES lit:NO milliamps:0];
        [ctrl y700FitBelow:(NSView *)anchor];
        assert(NSEqualSizes(ctrl.preferredContentSize, original));
        check(container, 60, 1040, YES);
        puts("PASS status popover: 60 display geometries, both modes, last card reachable, original size restored");
    }
}
