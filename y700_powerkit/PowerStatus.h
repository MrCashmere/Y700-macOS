// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#pragma once
#import <Foundation/Foundation.h>
#import <IOKit/IOKitLib.h>

static NSString *y7Label(NSString *cn, NSString *en) {
#ifdef Y700_USB_STATUS
    return [NSBundle.mainBundle.preferredLocalizations.firstObject hasPrefix:@"zh"] ? cn : en;
#else
    return [NSLocale.preferredLanguages.firstObject hasPrefix:@"zh"] ? cn : en;
#endif
}

#ifdef Y700_USB_STATUS
#import "UsbStatus.h"
#endif

static BOOL y7ModeReady(NSDictionary *p) {
    return [p[@"EldenChargeCtrlEnabled"] boolValue] && [p[@"EldenChargeControlReady"] boolValue] &&
           [p[@"EldenChargeTelemetryValid"] boolValue] && ![p[@"EldenChargeWritePending"] boolValue] &&
           ![p[@"EldenFwCtrlClearPending"] boolValue];
}

static BOOL y7MayClear(NSDictionary *p) {
    NSNumber *start = p[@"EldenFirmwareProtectionStartPct"], *end = p[@"EldenFirmwareProtectionEndPct"];
    return y7ModeReady(p) && [p[@"EldenFirmwareProbeComplete"] boolValue] &&
           [p[@"EldenFwCtrlClearAllowed"] boolValue] &&
           [p[@"EldenFirmwareProtectionActive"] boolValue] && [p[@"EldenChargeModeCode"] isEqual:@0] &&
           [p[@"EldenFirmwareProtectionSource"] isEqual:@"battmgr-ctrl"] &&
           [start isKindOfClass:NSNumber.class] && [end isKindOfClass:NSNumber.class] &&
           start.integerValue >= 0 && start.integerValue < end.integerValue && end.integerValue <= 100 &&
           [p[@"Y700PowerRegistryID"] isKindOfClass:NSNumber.class] &&
           [p[@"EldenChargeInputGeneration"] isKindOfClass:NSNumber.class] &&
           ([p[@"EldenChargeInputPort"] isEqual:@1] || [p[@"EldenChargeInputPort"] isEqual:@2]) &&
           [p[@"EldenFwCtrlClearWritesOk"] isKindOfClass:NSNumber.class] &&
           ![p[@"EldenChargeReadbackMismatch"] boolValue];
}

static BOOL y7SameInput(NSDictionary *before, NSDictionary *after) {
    for (NSString *key in @[@"Y700PowerRegistryID", @"EldenChargeInputPort", @"EldenChargeInputGeneration"])
        if (![before[key] isEqual:after[key]]) return NO;
    return YES;
}

static BOOL y7SameLimit(NSDictionary *shown, NSDictionary *fresh) {
    if (!y7MayClear(shown) || !y7MayClear(fresh) || !y7SameInput(shown,fresh)) return NO;
    for (NSString *key in @[@"EldenFirmwareProtectionStartPct",
                            @"EldenFirmwareProtectionEndPct", @"EldenFwCtrlClearWritesOk"])
        if (![shown[key] isEqual:fresh[key]]) return NO;
    return YES;
}

// Success belongs to this request only if its acknowledgement count advanced
// AND a subsequent device read confirmed that the standard limit is off.
static BOOL y7ClearConfirmed(NSDictionary *before, NSDictionary *after) {
    return y7MayClear(before) && y7SameInput(before,after) &&
           [after[@"EldenFwCtrlClearVerified"] boolValue] && [after[@"EldenFwCtrlClearPending"] isEqual:@NO] &&
           [after[@"EldenChargeTelemetryValid"] boolValue] && [after[@"EldenFirmwareProtectionActive"] isEqual:@NO] &&
           [after[@"EldenFwCtrlClearWritesOk"] isKindOfClass:NSNumber.class] &&
           [after[@"EldenFwCtrlClearWritesOk"] unsignedIntValue] == [before[@"EldenFwCtrlClearWritesOk"] unsignedIntValue]+1u;
}

static NSString *y7Degrees(NSNumber *value, int scale) {
    if (![value isKindOfClass:NSNumber.class]) return @"—";
    double c = (int32_t)value.unsignedIntValue / (double)scale;
    return c > -40 && c < 150 ? [NSString stringWithFormat:@"%.1f °C",c] : @"—";
}

static NSString *y7Firmware(NSDictionary *p) {
    if ([p[@"EldenFwCtrlClearPending"] boolValue])
        return y7Label(@"正在核实解除结果…", @"Checking firmware settings…");
    BOOL complete = [p[@"EldenFirmwareProbeComplete"] boolValue];
    BOOL active = [p[@"EldenFirmwareProtectionActive"] boolValue];
    BOOL verified = [p[@"EldenFwCtrlClearVerified"] boolValue];
    if (![p[@"EldenChargeTelemetryValid"] boolValue] || !p[@"EldenFirmwareProtectionActive"] ||
        (!complete && !active && !verified))
        return y7Label(@"固件保护状态未知", @"Firmware protection unknown");
    if (active) {
        NSString *src = p[@"EldenFirmwareProtectionSource"];
        NSDictionary *names = @{@"battmgr-ctrl":@"BATTMGR", @"lenovo-window":@"Lenovo",
                                @"lenovo-eu":@"Lenovo EU", @"lenovo-inhibit":y7Label(@"联想禁充", @"Lenovo inhibit")};
        int lo = [p[@"EldenFirmwareProtectionStartPct"] intValue];
        int hi = [p[@"EldenFirmwareProtectionEndPct"] intValue];
        NSString *range = p[@"EldenFirmwareProtectionStartPct"] && lo >= 0 && lo < hi && hi <= 100 ? [NSString stringWithFormat:@" %d–%d%%",lo,hi] : @"";
        return [NSString stringWithFormat:@"%@%@%@%@", names[src ?: @""] ?: y7Label(@"固件保护", @"Firmware protection"),
                range, [p[@"EldenFirmwareProtectionHeld"] boolValue] ? y7Label(@" · 已暂停", @" · paused") : @"",
                complete ? @"" : y7Label(@" · 读数不完整", @" · incomplete data")];
    }
    if (verified && !complete)
        return y7Label(@"已确认 BATTMGR 关闭，其他保护状态未知", @"BATTMGR off, other protection unknown");
    if (verified)
        return y7Label(@"已回读确认 BATTMGR 解除", @"BATTMGR cleared and verified");
    return y7Label(@"暂未检测到固件限充", @"No firmware limit detected yet");
}

static NSString *y7ControlState(NSDictionary *p) {
    if (!p) return y7Label(@"电源服务不可用", @"Power service unavailable");
    if (![p[@"EldenChargeCtrlEnabled"] boolValue]) return y7Label(@"只读模式", @"Read only");
    NSString *status = p[@"EldenChargeControlStatus"];
    if ([status isEqual:@"offline"]) return y7Label(@"电源服务离线", @"Power service offline");
    if (![p[@"EldenChargeTelemetryValid"] boolValue] || [status isEqual:@"invalid-telemetry"])
        return y7Label(@"电池读数不完整或已过期", @"Battery readings incomplete or stale");
    if ([status isEqual:@"unknown-fcc"]) return y7Label(@"未读到原始充电上限", @"Original current unavailable");
    if ([status isEqual:@"unsupported-fcc"]) return y7Label(@"保留固件原始电流限制", @"Keeping firmware current limit");
    if ([p[@"EldenChargeWritePending"] boolValue])
        return y7Label(@"等待电流上限回读", @"Waiting for current limit readback");
    if ([p[@"EldenChargeReadbackMismatch"] boolValue])
        return y7Label(@"未能确认充电设置，请核对电流", @"Charge setting unconfirmed. Check current.");
    if ([p[@"EldenFwCtrlClearPending"] boolValue]) return y7Label(@"核实固件设置中", @"Verifying firmware settings");
    if ([status isEqual:@"switching-input"]) return y7Label(@"双口供电变化中，暂缓切档", @"Dual input changing, controls paused");
    if (!y7ModeReady(p)) return [status isEqual:@"recovering"] ?
        y7Label(@"恢复原始电流中", @"Restoring original current") : y7Label(@"等待有效读数", @"Waiting for data");
    if ([p[@"EldenChargeHeld"] boolValue]) {
        if ([p[@"EldenChargeThermalHeld"] boolValue]) return y7Label(@"温度保护 · 已暂停充电", @"Thermal hold confirmed");
        return y7Label(@"已暂停充电", @"Charging paused");
    }
    if ([p[@"EldenChargeDirty"] boolValue] || [p[@"EldenChargeThermalHeld"] boolValue])
        return y7Label(@"等待电源控制器确认", @"Waiting for controller");
    return y7Label(@"充电控制就绪", @"Charge control ready");
}
