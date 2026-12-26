// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#define Y700_USB_STATUS 1
#import "PowerStatus.h"
#include <assert.h>
#include "test_usb.inc"
int main(int argc, const char **argv) {
    @autoreleasepool {
        usbStatus();
        if (argc>1) {
            BOOL zh=!strcmp(argv[1],"zh");
            assert(zh || !strcmp(argv[1],"en"));
            assert([NSLocalizedString(@"header.more.tip",nil) isEqual:(zh?@"更多选项":@"More Options")]);
            assert([y7UsbLines(nil,0)[0] isEqual:(zh?@"USB-C · 未知":@"USB-C · Unknown")]);
        }
        assert(!y7ModeReady(nil) && !y7MayClear(nil));
        assert([y7Degrees(nil,1000) isEqual:@"—"]);
        assert([y7Degrees(@3250,100) isEqual:@"32.5 °C"]);
        assert([y7Degrees(@41900,1000) isEqual:@"41.9 °C"]);
        assert([y7Degrees(@((uint32_t)-25),10) isEqual:@"-2.5 °C"]);
        assert([y7Degrees(@(INT32_MAX),10) isEqual:@"—"]);
        NSMutableDictionary *p = [@{@"EldenChargeTelemetryValid":@YES, @"EldenChargeCtrlEnabled":@YES, @"EldenChargeControlReady":@YES,
            @"EldenFwCtrlClearAllowed":@YES, @"EldenChargeModeCode":@0, @"EldenFirmwareProtectionActive":@YES,
            @"EldenFirmwareProtectionSource":@"battmgr-ctrl", @"EldenFirmwareProtectionStartPct":@40,
            @"EldenFirmwareProtectionEndPct":@60, @"Y700PowerRegistryID":@123, @"EldenFwCtrlClearWritesOk":@4,
            @"EldenChargeInputGeneration":@1, @"EldenChargeInputPort":@1, @"EldenFwCtrlClearPending":@NO,
            @"EldenFirmwareProbeComplete":@YES} mutableCopy];
        assert(y7ModeReady(p) && y7MayClear(p));
        p[@"EldenFirmwareProbeComplete"] = @NO;
        assert(!y7MayClear(p) && [y7Firmware(p) containsString:y7Label(@"读数不完整",@"incomplete data")]);
        p[@"EldenFirmwareProtectionActive"] = @NO;
        assert([y7Firmware(p) isEqual:y7Label(@"固件保护状态未知", @"Firmware protection unknown")]);
        [p removeObjectForKey:@"EldenFirmwareProbeComplete"];
        assert([y7Firmware(p) isEqual:y7Label(@"固件保护状态未知", @"Firmware protection unknown")]);
        p[@"EldenFirmwareProbeComplete"] = @YES;
        assert([y7Firmware(p) isEqual:y7Label(@"暂未检测到固件限充",@"No firmware limit detected yet")]);
        p[@"EldenFirmwareProtectionActive"] = @YES;
        assert(y7SameLimit(p,[p copy]));
        for (NSString *key in @[@"Y700PowerRegistryID", @"EldenChargeInputGeneration", @"EldenChargeInputPort",
                                @"EldenFirmwareProtectionStartPct",
                                @"EldenFirmwareProtectionEndPct", @"EldenFwCtrlClearWritesOk"]) {
            NSMutableDictionary *changed = [p mutableCopy];
            changed[key] = @([p[key] intValue]+1);
            assert(y7MayClear(changed) && !y7SameLimit(p,changed));
            [changed removeObjectForKey:key];
            assert(!y7MayClear(changed) && !y7SameLimit(p,changed));
        }
        assert([y7Firmware(p) containsString:@"40–60%"]);
        p[@"EldenChargeDirty"] = @YES;
        p[@"EldenChargeHeld"] = @YES;
        assert([y7ControlState(p) isEqual:y7Label(@"已暂停充电",@"Charging paused")]);
        for (NSString *k in @[@"EldenChargeCtrlEnabled", @"EldenChargeControlReady",
                              @"EldenFwCtrlClearAllowed", @"EldenFirmwareProtectionActive"]) {
            p[k] = @NO;
            assert(!y7MayClear(p));
            p[k] = @YES;
        }
        p[@"EldenChargeWritePending"] = @YES;
        assert(!y7ModeReady(p) && !y7MayClear(p));
        assert([y7ControlState(p) isEqual:y7Label(@"等待电流上限回读", @"Waiting for current limit readback")]);
        p[@"EldenChargeWritePending"] = @NO;
        p[@"EldenChargeReadbackMismatch"] = @YES;
        assert(y7ModeReady(p) && !y7MayClear(p)); // can still select Standard
        p[@"EldenChargeControlStatus"] = @"unsupported-fcc";
        assert([y7ControlState(p) isEqual:y7Label(@"保留固件原始电流限制", @"Keeping firmware current limit")]);
        p[@"EldenChargeReadbackMismatch"] = @NO;
        p[@"EldenChargeControlReady"] = @NO;
        p[@"EldenChargeControlStatus"] = @"switching-input";
        assert(!y7MayClear(p) && !y7ModeReady(p));
        assert([y7ControlState(p) isEqual:y7Label(@"双口供电变化中，暂缓切档",@"Dual input changing, controls paused")]);
        p[@"EldenChargeControlReady"] = @YES;
        p[@"EldenChargeControlStatus"] = @"ready";
        p[@"EldenChargeTelemetryValid"] = @NO;
        assert(!y7ModeReady(p) && !y7MayClear(p));
        assert([y7Firmware(p) isEqual:y7Label(@"固件保护状态未知", @"Firmware protection unknown")]);
        p[@"EldenChargeTelemetryValid"] = @YES;
        p[@"EldenFwCtrlClearWritesOk"] = @4;
        NSMutableDictionary *after = [p mutableCopy];
        after[@"EldenFwCtrlClearVerified"] = @YES;
        after[@"EldenFirmwareProtectionActive"] = @NO;
        assert(!y7ClearConfirmed(p,after));
        after[@"EldenFwCtrlClearWritesOk"] = @5;
        assert(y7ClearConfirmed(p,after));
        after[@"EldenFirmwareProbeComplete"] = @NO;
        assert(y7ClearConfirmed(p,after) && [y7Firmware(after) containsString:y7Label(@"其他保护状态未知",@"other protection unknown")]);
        after[@"EldenFirmwareProbeComplete"] = @YES;
        after[@"EldenChargeInputGeneration"] = @0x100000001ULL; // same low word, different connection
        assert(!y7ClearConfirmed(p,after));
        after[@"EldenChargeInputGeneration"] = @1;
        for (NSNumber *port in @[@0,@2,@3]) {
            after[@"EldenChargeInputPort"] = port;
            assert(!y7ClearConfirmed(p,after));
        }
        after[@"EldenChargeInputPort"] = @1;
        after[@"Y700PowerRegistryID"] = @124;
        assert(!y7ClearConfirmed(p,after));
        after[@"Y700PowerRegistryID"] = @123;
        after[@"EldenFwCtrlClearWritesOk"] = @6;
        assert(!y7ClearConfirmed(p,after));
        after[@"EldenFwCtrlClearWritesOk"] = @5;
        [after removeObjectForKey:@"EldenFirmwareProtectionActive"];
        assert(!y7ClearConfirmed(p,after));
        after[@"EldenFirmwareProtectionActive"] = @NO;
        after[@"EldenFwCtrlClearPending"] = @YES;
        assert(!y7ClearConfirmed(p,after));
        after[@"EldenFwCtrlClearPending"] = @NO;
        after[@"EldenFwCtrlClearVerified"] = @NO;
        assert(!y7ClearConfirmed(p,after));
        p[@"EldenFwCtrlClearPending"] = @YES;
        assert(!y7MayClear(p) && !y7ModeReady(p));
        p[@"EldenFwCtrlClearPending"] = @NO;
        for (NSNumber *mode in @[@1,@2,@3]) {
            p[@"EldenChargeModeCode"] = mode;
            assert(!y7MayClear(p));
        }
        p[@"EldenChargeModeCode"] = @0;
        for (NSString *src in @[@"lenovo-inhibit", @"lenovo-eu", @"lenovo-window", @"unknown"]) {
            p[@"EldenFirmwareProtectionSource"] = src;
            assert(!y7MayClear(p));
        }
        puts("PASS menu, units, charge modes, incomplete firmware data, BATTMGR window, service, port, 64-bit connection and readback interlocks");
    }
}
