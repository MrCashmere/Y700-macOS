// SPDX-License-Identifier: LicenseRef-MITNC-1.0
// Same selectors and registry values as the menu. Do not query IOKit.
static void usbStatus(void) {
    const uint64_t at=UINT64_C(0x123456789);
    assert(y7UsbNow()<UINT64_MAX && y7UsbMillis(24000000,125,3)==1000);
    assert(y7UsbMillis(UINT64_MAX,1,1)==UINT64_MAX/1000000);
    assert(y7UsbMillis(UINT64_MAX,UINT32_MAX,1)==UINT64_MAX);
    assert(y7UsbMillis(1,0,1)==UINT64_MAX && y7UsbMillis(1,1,0)==UINT64_MAX);
    NSArray *unknown=y7UsbLines(nil,at);
    assert(unknown.count==2);
    assert([unknown[0] isEqual:@"USB-C · 未知"] || [unknown[0] isEqual:@"USB-C · Unknown"]);
    assert([unknown[1] isEqual:@"主机角色和控制器状态未知"] ||
           [unknown[1] isEqual:@"Host role and controller unknown"]);
    const uint64_t mouse=y7UsbRoute(2,Y7UsbPeripheral,at);
    for (id bad in @[@NO,@YES,@0,NSNull.null,@"2",@[],@{},@((double)mouse),@(-1),
                     @(mouse|1),@(mouse|(1ull<<63)),@(mouse^256),@(mouse|512),@(mouse|2048),
                     @(y7UsbRoute(1,Y7UsbPower,at)),@(y7UsbRoute(0,Y7UsbPc,at)),
                     @(y7UsbRoute(0,15,at)),@(y7UsbRoute(0,Y7UsbChecking,at))]) {
        assert([y7UsbLines(@{@"Y700DataRoute":bad},at) isEqual:unknown]);
    }
    assert([y7UsbLines(@{@"Y700InputPort":@1},at) isEqual:unknown]);
    NSArray *en=@[@"Unconfirmed",@"Checking",@"Selection failed",@"Expired",@"No data",@"PD power only",
                  @"Computer",@"Peripheral",@"Peripheral preferred"];
    NSArray *zh=@[@"未确认",@"检查中",@"选口失败",@"已过期",@"无数据",@"仅 PD 供电",
                  @"电脑",@"外设",@"已复核，外设优先"];
    NSArray *reason=[unknown[0] isEqual:@"USB-C · 未知"] ? zh : en;
    BOOL cn=reason==zh;
    for (unsigned why=0;why<=Y7UsbPreferred;++why) {
        BOOL data=why>=Y7UsbPc, timed=data || why==Y7UsbMuxFailed || why==Y7UsbPower || why==Y7UsbNone;
        for (unsigned port=data?1:0;port<=(data?2u:0u);++port) {
            for (unsigned users=0;users<4;++users) {
                uint64_t raw=y7UsbRoute(port,why,timed?at:0)|(users<<6);
                NSDictionary *p=@{@"Y700DataRoute":@(raw),@"Y700InputPort":@1,@"EldenChargeInputPort":@1};
                NSArray<NSString *> *lines=y7UsbLines(p,at);
                assert(lines.count==2 && [lines[0] containsString:reason[why]]);
                assert([lines[0] containsString:@"C1"]==(port==1));
                assert([lines[0] containsString:@"C2"]==(port==2));
                assert([lines[0] containsString:@"USB 2.0"]==(port==2));
                assert([lines[1] containsString:(users&1 ? (cn?@"主机角色已上报":@"Host role reported") :
                                                          (cn?@"未上报主机角色":@"No host role reported"))]);
                assert([lines[1] containsString:(users&2 ? (cn?@"xHCI 借用中":@"xHCI loan held") :
                                                          (cn?@"xHCI 未借用":@"No xHCI loan"))]);
                assert([lines isEqual:y7UsbLines(@{@"Y700DataRoute":@(raw)},at+15000)]);
                assert(!y7MayClear(p) && !y7ModeReady(p));
                for (NSNumber *clock in @[@(at-1),@(at+15001),@(UINT64_MAX)]) {
                    NSArray *late=y7UsbLines(p,clock.unsignedLongLongValue);
                    assert([late[1] isEqual:lines[1]]);
                    assert([late[0] containsString:reason[timed?Y7UsbExpired:why]]);
                    assert(![late[0] containsString:@"C1"] && ![late[0] containsString:@"C2"]);
                }
            }
        }
    }
    puts("PASS USB-C menu, both ports, roles, loans, wire types, invalid combinations and monotonic freshness");
}
