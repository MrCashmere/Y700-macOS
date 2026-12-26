// SPDX-License-Identifier: LicenseRef-MITNC-1.0
- (NSDictionary *)y7Snapshot:(io_service_t)svc {
    if (!svc) return nil;
    uint64_t entryID = 0;
    if (IORegistryEntryGetRegistryEntryID(svc, &entryID) != KERN_SUCCESS) return nil;
    CFMutableDictionaryRef props = NULL;
    kern_return_t kr = IORegistryEntryCreateCFProperties(svc, &props, NULL, 0);
    NSMutableDictionary *result = CFBridgingRelease(props);
    if (kr != KERN_SUCCESS || !result) return nil;
    result[@"Y700PowerRegistryID"] = @(entryID);
    return result;
}

- (NSDictionary *)y7ReadPower:(const char *)name {
    io_service_t svc = IOServiceGetMatchingService(kIOMainPortDefault, IOServiceMatching(name));
    if (!svc) return nil;
    NSDictionary *result = [self y7Snapshot:svc];
    IOObjectRelease(svc);
    return result;
}

- (void)y7PowerAlert:(NSString *)text {
    NSAlert *a = [NSAlert new];
    a.messageText = y7Label(@"充电保护", @"Charge protection");
    a.informativeText = text;
    [a runModal];
}

- (void)y7SetCharge:(NSMenuItem *)sender {
    BOOL clear = sender.tag == 4;
    if (sender.tag < 0 || sender.tag > 4) return;
    NSDictionary *shown = sender.representedObject;
    if (clear) {
        if (!y7MayClear(shown)) return;
        NSAlert *a = [NSAlert new];
        a.messageText = [NSString stringWithFormat:y7Label(@"解除 %@ 限充？", @"Clear the %@ limit?"), y7Firmware(shown)];
        a.informativeText = y7Label(@"这会修改固件设置，重启后可能仍有效。联想专用保护和温度保护将保留。",
                                    @"This can persist across restarts. Lenovo-specific and thermal protection stay in place.");
        [a addButtonWithTitle:y7Label(@"取消", @"Cancel")];
        [a addButtonWithTitle:y7Label(@"解除限充", @"Clear limit")];
        if ([a runModal] != NSAlertSecondButtonReturn) return;
    }
    io_service_t svc = IOServiceGetMatchingService(kIOMainPortDefault, IOServiceMatching("ErhaiPower"));
    NSDictionary *fresh = [self y7Snapshot:svc];
    if (clear ? !y7SameLimit(shown, fresh) : !y7ModeReady(fresh)) {
        if (svc) IOObjectRelease(svc);
        [self y7PowerAlert:y7Label(@"电源状态已变化，请重新打开菜单核对。", @"Power state changed. Reopen the menu to check.")];
        return;
    }
    NSDictionary *request = clear ? @{@"elden-clear-fw-charge-ctrl":@1,
                                      @"elden-clear-input-generation":shown[@"EldenChargeInputGeneration"]}
                                  : @{@"elden-charge-mode":@(sender.tag)};
    kern_return_t kr = IORegistryEntrySetCFProperties(svc, (__bridge CFTypeRef)request);
    IOObjectRelease(svc);
    if (kr != KERN_SUCCESS) {
        [self y7PowerAlert:[NSString stringWithFormat:@"%@ (0x%08x)",y7Label(@"请求未受理", @"Request rejected"),kr]];
    } else if (clear) {
        [self y7VerifyClear:fresh attempts:13];
    }
}

// Two independent 12-second deadlines cover the fresh probe and the readback.
// Polling only reads the registry. Never submit another clear on a timeout.
- (void)y7VerifyClear:(NSDictionary *)before attempts:(unsigned)remaining {
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 2 * NSEC_PER_SEC), dispatch_get_main_queue(), ^{
        NSDictionary *now = [self y7ReadPower:"ErhaiPower"];
        if (y7ClearConfirmed(before, now)) {
            [self y7PowerAlert:y7Firmware(now)];
        } else if (remaining > 1 && y7SameInput(before,now) && [now[@"EldenFwCtrlClearPending"] boolValue]) {
            [self y7VerifyClear:before attempts:remaining-1];
        } else {
            [self y7PowerAlert:y7Label(@"尚未确认解除，请在菜单中查看固件状态。",
                                       @"Clear unconfirmed. Check firmware status in the menu.")];
        }
    });
}

- (void)y7RefreshPower {
    NSMenuItem *root = [self.adminMenu itemWithTag:7322];
#ifdef Y700_USB_STATUS
    root.title = y7Label(@"USB、充电保护与温度", @"USB, charging & temperatures");
#endif
    NSDictionary *p = [self y7ReadPower:"ErhaiPower"];
    NSDictionary *b = [self y7ReadPower:"AppleSmartBattery"];
    NSDictionary *t = [self y7ReadPower:"Sm8750Thermal"];
    NSMenu *menu = [[NSMenu alloc] initWithTitle:root.title];
    menu.autoenablesItems = NO;
    [menu addItem:[NSMenuItem sectionHeaderWithTitle:y7ControlState(p)]];
    NSArray *modes = @[y7Label(@"标准充电", @"Standard"), y7Label(@"旁路 · 暂停充电", @"Bypass · pause charging"),
                       y7Label(@"限充 80%", @"Limit to 80%"), y7Label(@"保护区间 40–60%", @"Maintain 40–60%")];
    for (NSNumber *mode in @[@0,@2,@3,@1]) {
        NSMenuItem *item = [menu addItemWithTitle:modes[mode.integerValue] action:@selector(y7SetCharge:) keyEquivalent:@""];
        item.target = self;
        item.tag = mode.integerValue;
        item.enabled = y7ModeReady(p);
        item.state = [mode isEqual:p[@"EldenChargeModeCode"]] ? NSControlStateValueOn : NSControlStateValueOff;
    }
    [menu addItem:NSMenuItem.separatorItem];
    [menu addItem:[NSMenuItem sectionHeaderWithTitle:y7Firmware(p)]];
    NSMenuItem *clear = [menu addItemWithTitle:y7Label(@"解除 BATTMGR 限充…", @"Clear BATTMGR limit…")
                                       action:@selector(y7SetCharge:) keyEquivalent:@""];
    clear.enabled = y7MayClear(p);
    clear.representedObject = p;
    clear.target = self;
    clear.tag = 4;
    [menu addItem:NSMenuItem.separatorItem];
    [menu addItem:[NSMenuItem sectionHeaderWithTitle:[NSString stringWithFormat:@"CPU %@   GPU %@",
        y7Degrees(t[@"hottest-cpu-deci-c"],10), y7Degrees(t[@"gpu-temp-deci-c"],10)]]];
    [menu addItem:[NSMenuItem sectionHeaderWithTitle:[NSString stringWithFormat:@"%@ %@   %@ %@",
        y7Label(@"电池", @"Battery"),y7Degrees(b[@"Temperature"],100), y7Label(@"机身", @"Skin"),y7Degrees(t[@"skin-mC"],1000)]]];
#ifdef Y700_USB_STATUS
    [menu addItem:NSMenuItem.separatorItem];
    for (NSString *line in y7UsbLines(p,y7UsbNow()))
        [menu addItem:[NSMenuItem sectionHeaderWithTitle:line]];
#endif
    root.submenu = menu;
}
