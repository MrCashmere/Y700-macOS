// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#pragma once
#include <unistd.h>
#include <IOKit/IOKitLib.h>
#include "PanelMirror.h"

// Snapshot only the current output when the menu opens. No monitor
// identity, EDID or device-specific information is requested.
static NSString *y7DPOutput(void) {
    io_service_t dp=IOServiceGetMatchingService(kIOMainPortDefault,IOServiceMatching("Sm8750Dp"));
    if(!dp)return nil;
    id mode=CFBridgingRelease(IORegistryEntryCreateCFProperty(dp,CFSTR("Y700DPOutput"),NULL,0));
    IOObjectRelease(dp);
    return [mode isKindOfClass:[NSString class]] && [mode length]>0 && [mode length]<96 ? mode:nil;
}

// Invoked only in a dedicated, short-lived copy of ErhaiStatus. The parent
// never owns an app-only mirror configuration and can cancel by stopping it.
static pid_t y7Parent;
static int y7TrialReady(void) {
    if(y7Parent<=1 || getppid()!=y7Parent)return 0;
    @autoreleasepool {
        NSDictionary *s=CFBridgingRelease(CGSessionCopyCurrentDictionary());
        return [s[(__bridge NSString *)kCGSessionOnConsoleKey] boolValue] &&
               [s[@"kCGSessionLoginDoneKey"] boolValue] &&
               ![s[@"CGSSessionScreenIsLocked"] boolValue];
    }
}
static void y7TrialTick(void) {
    @autoreleasepool {
        [NSThread sleepForTimeInterval:0.25];
    }
}
static int y7TrialMain(void) {
    y7Parent=getppid();
    NSProcessInfo *info=NSProcessInfo.processInfo;
    id activity=[info beginActivityWithOptions:NSActivityUserInitiatedAllowingIdleSystemSleep
                                      reason:@"Temporary panel mirror trial"];
    int result=y7RunTrial(y7TrialReady,y7TrialTick);
    [info endActivity:activity];
    return result;
}
static NSTask *y7Trial;
static NSString *y7TrialStatus(void) {
    if(!y7Trial)return L(@"touch.idle");
    if(y7Trial.running)return L(@"touch.running");
    if(y7Trial.terminationReason!=NSTaskTerminationReasonExit)return L(@"touch.ended");
    switch(y7Trial.terminationStatus){
        case 0:return L(@"touch.finished");
        case 1:return L(@"touch.ended");
        case 2:return L(@"touch.timeout");
        case 3:return L(@"touch.already");
        case 4:return L(@"touch.denied");
        default:return L(@"touch.invalid");
    }
}

// The menu reads two fixed sysctls only on request. Do not collect device
// identities, positions, key codes, window titles or cursor images.
static int y7ReadStatus(const char *key,char *line,size_t capacity) {
    size_t n=capacity;
    return !sysctlbyname(key,line,&n,NULL,0) && n && n<=capacity && !line[n-1];
}
static NSString *y7TouchStatus(void) {
    char line[256];
    unsigned direct,keyboard,filtered,enabled,view,rotation,axes;
    if(!y7ReadStatus("machdep.y700_touch_path",line,sizeof(line)) ||
       sscanf(line,"direct %u keyboard %u filtered %u enabled %u mirror %u rotation %u axes %u",
              &direct,&keyboard,&filtered,&enabled,&view,&rotation,&axes)!=7)return L(@"touch.noTouch");
    NSString *status=view ? [NSString stringWithFormat:L(@"touch.viewport"),rotation,axes] : L(@"touch.native");
    return [NSString stringWithFormat:L(@"touch.counts"),direct,keyboard,filtered,
            enabled?L(@"touch.on"):L(@"touch.off"),status];
}
static NSString *y7CursorStatus(void) {
    char line[256];
    unsigned layer,show,hide,dpu,shown,hidden,failed,latched,boot,bootfail;
    if(!y7ReadStatus("machdep.y700_cursor_path",line,sizeof(line)) ||
       sscanf(line,"layer %u show %u hide %u dpu %u shown %u hidden %u failed %u latched %u boot %u bootfail %u",
              &layer,&show,&hide,&dpu,&shown,&hidden,&failed,&latched,&boot,&bootfail)!=10 ||
       layer>2 || dpu>2)return L(@"touch.noCursor");
    NSArray *values=@[L(@"touch.unknown"),L(@"touch.hide"),L(@"touch.show")];
    return [NSString stringWithFormat:L(@"touch.cursor"),values[layer],show,hide,
            values[dpu],shown,hidden,failed,latched,boot,bootfail];
}
static NSString *y7LocalReport(void) {
    CGDirectDisplayID d=builtinPanelDisplay();
    NSString *role=L(@"touch.unknown");
    if(d && CGDisplayIsBuiltin(d)){
        NSString *route=!CGDisplayIsInMirrorSet(d)?L(@"touch.none"):
            CGDisplayMirrorsDisplay(d)?L(@"touch.external"):L(@"touch.panel");
        role=[NSString stringWithFormat:@"%.0f° · %@",CGDisplayRotation(d),route];
    }
    return [NSString stringWithFormat:@"%@\n%@\n\n%@\n\n%@\n\n%@",role,
            y7TrialStatus(),y7TouchStatus(),y7CursorStatus(),L(@"touch.note")];
}
