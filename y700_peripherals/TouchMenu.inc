// SPDX-License-Identifier: LicenseRef-MITNC-1.0
- (void)y7TogglePanel:(NSMenuItem *)sender {
    (void)sender;
    [NSUserDefaults.standardUserDefaults setBool:y7PreferPanel() forKey:y7OptOut];
    y7CheckMirror();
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
    [menu addItemWithTitle:L(@"touch.report") action:@selector(y7ShowReport:) keyEquivalent:@""].target=self;
}
- (void)y7AddTools:(NSMenu *)menu {
    NSString *output=y7DPOutput();
    if(output)[menu insertItem:[NSMenuItem sectionHeaderWithTitle:output] atIndex:0];
    [menu addItem:[NSMenuItem separatorItem]];
    NSMenuItem *item=[menu addItemWithTitle:L(@"touch.prefer") action:@selector(y7TogglePanel:) keyEquivalent:@""];
    item.target=self;
    item.state=y7PreferPanel()?NSControlStateValueOn:NSControlStateValueOff;
}
