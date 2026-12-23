// SPDX-License-Identifier: LicenseRef-MITNC-1.0
- (void)y7ToggleTrial:(NSMenuItem *)sender {
    (void)sender;
    if(y7Trial.running){
        [y7Trial terminate];
        return;
    }
    NSTask *task=[NSTask new];
    task.executableURL=NSBundle.mainBundle.executableURL;
    task.arguments=@[@"--y700-panel-source"];
    if(!task.executableURL || ![task launchAndReturnError:NULL]){NSBeep();return;}
    y7Trial=task;
}
- (void)y7ShowReport:(NSMenuItem *)sender {
    (void)sender;
    NSAlert *a=[NSAlert new];
    a.messageText=L(@"touch.report");
    a.informativeText=y7LocalReport();
    [a runModal];
}
- (void)y7AddStatus {
    NSMenu *menu=self.adminMenu;
    _y7KeyboardAxes=[menu addItemWithTitle:@"" action:@selector(y7ToggleAxes:) keyEquivalent:@""];
    _y7KeyboardAxes.target=self;
    _y7KeyboardAxes.hidden=YES;
    [menu addItemWithTitle:L(@"touch.report") action:@selector(y7ShowReport:) keyEquivalent:@""].target=self;
}
- (void)y7ToggleAxes:(NSMenuItem *)item {
    [self saveTouchPreference:item.state==NSControlStateValueOn?kCFBooleanFalse:kCFBooleanTrue
                       forKey:(__bridge CFStringRef)item.representedObject];
}
- (void)y7AddTools:(NSMenu *)menu display:(CGDirectDisplayID)d angle:(int)angle {
    NSString *output=y7DPOutput();
    if(output)[menu insertItem:[NSMenuItem sectionHeaderWithTitle:output] atIndex:0];
    if(angle && !CGDisplayIsInMirrorSet(d) && _keyboardPointerMenuItem.state==NSControlStateValueOn){
        NSString *key=[NSString stringWithFormat:@"Y700KeyboardDesktop%d",angle];
        _y7KeyboardAxes.title=[NSString stringWithFormat:L(@"touch.keyboard"),angle];
        _y7KeyboardAxes.representedObject=key;
        _y7KeyboardAxes.state=CFPreferencesGetAppBooleanValue((__bridge CFStringRef)key,ROTATION_DOMAIN,NULL)
            ?NSControlStateValueOn:NSControlStateValueOff;
        _y7KeyboardAxes.hidden=NO;
    }
    [menu addItem:[NSMenuItem separatorItem]];
    NSString *title=y7Trial.running?L(@"touch.stop"):L(@"touch.start");
    NSMenuItem *item=[menu addItemWithTitle:title action:@selector(y7ToggleTrial:) keyEquivalent:@""];
    item.target=self;
}
