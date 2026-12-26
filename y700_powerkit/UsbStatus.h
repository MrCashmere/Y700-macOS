// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#pragma once
#import <mach/mach_time.h>
#include "../y700_turnipmetal/UsbRoute.h"

// Match ErhaiPower::uptimeMs, including its exclusion of deep sleep.
static uint64_t y7UsbMillis(uint64_t ticks, uint32_t numer, uint32_t denom) {
    if (!numer || !denom) return UINT64_MAX;
    __uint128_t ms=(__uint128_t)ticks*numer/denom/1000000;
    return ms > UINT64_MAX ? UINT64_MAX : (uint64_t)ms;
}
static uint64_t y7UsbNow(void) {
    mach_timebase_info_data_t base;
    if (mach_timebase_info(&base)!=KERN_SUCCESS) return UINT64_MAX;
    return y7UsbMillis(mach_absolute_time(),base.numer,base.denom);
}

static NSArray<NSString *> *y7UsbLines(NSDictionary *snapshot, uint64_t now) {
    NSNumber *value=snapshot[@Y7_USB_ROUTE];
    NSArray *unknown=@[y7Label(@"USB-C · 未知", @"USB-C · Unknown"),
                       y7Label(@"主机角色和控制器状态未知", @"Host role and controller unknown")];
    if (![value isKindOfClass:NSNumber.class] ||
        CFGetTypeID((__bridge CFTypeRef)value)!=CFNumberGetTypeID() ||
        CFNumberIsFloatType((__bridge CFNumberRef)value)) return unknown;
    uint64_t raw=value.unsignedLongLongValue;
    if (raw>>63 || (raw&0xf00)!=Y7UsbVersion) return unknown;
    unsigned port=raw&3, reason=(raw>>2)&15;
    uint64_t at=raw>>12;
    BOOL timed=reason==Y7UsbMuxFailed || reason>=Y7UsbNone;
    if (reason>Y7UsbPreferred || port==3 || (port!=0)!=(reason>=Y7UsbPc) || (!timed && at))
        return unknown;
    if (timed && (now<at || now-at>Y7UsbFreshMs)) {
        port=0;
        reason=Y7UsbExpired;
    }
    NSString *why;
    switch (reason) {
        case Y7UsbUnknown:    why=y7Label(@"未确认", @"Unconfirmed"); break;
        case Y7UsbChecking:   why=y7Label(@"检查中", @"Checking"); break;
        case Y7UsbMuxFailed:  why=y7Label(@"选口失败", @"Selection failed"); break;
        case Y7UsbExpired:    why=y7Label(@"已过期", @"Expired"); break;
        case Y7UsbNone:       why=y7Label(@"无数据", @"No data"); break;
        case Y7UsbPower:      why=y7Label(@"仅 PD 供电", @"PD power only"); break;
        case Y7UsbPc:         why=y7Label(@"电脑", @"Computer"); break;
        case Y7UsbPeripheral: why=y7Label(@"外设", @"Peripheral"); break;
        case Y7UsbPreferred:  why=y7Label(@"已复核，外设优先", @"Peripheral preferred"); break;
        default: return unknown;
    }
    NSString *route=port==1 ? y7Label(@"USB-C 数据口 C1 长边", @"USB-C data · C1 long edge") :
                    port==2 ? y7Label(@"USB-C 数据口 C2 短边 USB 2.0", @"USB-C data · C2 short edge USB 2.0") :
                              y7Label(@"USB-C 数据口", @"USB-C data");
    // Role is an observation. Only confirmed return clears the loan.
    NSString *host=raw&Y7UsbRole ? y7Label(@"主机角色已上报", @"Host role reported") :
                                  y7Label(@"未上报主机角色", @"No host role reported");
    NSString *loan=raw&Y7UsbLoan ? y7Label(@"xHCI 借用中", @"xHCI loan held") :
                                  y7Label(@"xHCI 未借用", @"No xHCI loan");
    return @[[NSString stringWithFormat:@"%@ · %@",route,why],
             [NSString stringWithFormat:@"%@ · %@",host,loan]];
}
