// SPDX-License-Identifier: LicenseRef-MITNC-1.0
// Origin: Y700 adaptation of the large-scale menu behavior in 5ade1db.
// The header stays in the root view. Both modes use the same flipped document
// so the last card is reachable even when the window is shorter than requested.
- (void)y700FitBelow:(NSView *)button {
    _y7StatusButton = button;
    if (self.isViewLoaded) [self relayoutPopover];
}

- (void)viewWillAppear {
    [super viewWillAppear];
    [self relayoutPopover];
    [_y7Body.documentView scrollPoint:NSZeroPoint];
}

- (void)viewDidAppear {
    [super viewDidAppear];
    // Only a displayed popover knows the height of its actual window chrome.
    [self relayoutPopover];
}

- (CGFloat)y700MenuHeight:(CGFloat)natural header:(CGFloat)top {
    if (!_y7Body) {
        NSRect frame = _container.bounds;
        frame.origin.y = top;
        frame.size.height -= top;
        _y7Body = [[NSScrollView alloc] initWithFrame:frame];
        _y7Body.autoresizingMask = NSViewWidthSizable | NSViewHeightSizable;
        _y7Body.drawsBackground = NO;
        _y7Body.scrollerStyle = NSScrollerStyleOverlay;
        _y7Body.hasVerticalScroller = YES;
        _y7Body.autohidesScrollers = YES;
        ErhaiFlippedView *document = [[ErhaiFlippedView alloc] initWithFrame:NSZeroRect];
        [document addSubview:_dashboardGroup];
        [document addSubview:_customizeGroup];
        _y7Body.documentView = document;
        [_container addSubview:_y7Body];
    }
    [_y7Body.documentView setFrameSize:NSMakeSize(kPopoverWidth, natural - top)];
    NSView *button = _y7StatusButton;
    NSWindow *window = button.window;
    NSScreen *screen = window.screen;
    if (!screen) return natural;
    const NSRect anchor = [window convertRectToScreen:[button convertRect:button.bounds toView:nil]];
    const NSRect visible = screen.visibleFrame;
    CGFloat available = MIN(NSMaxY(visible), NSMinY(anchor)) - NSMinY(visible);
    NSWindow *panel = _effectView.window;
    if (panel.visible) available -= MAX(0, NSHeight(panel.frame) - NSHeight(_effectView.bounds));
    return MIN(natural, MAX(top, floor(available)));
}
