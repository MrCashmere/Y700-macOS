// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#pragma once
#include <unistd.h>
#include <IOKit/IOKitLib.h>
#include "PanelMirror.h"

// Check for active DP output before switching and on menu open. No monitor
// identity, EDID or device-specific information is requested.
static NSString *y7DPOutput(void) {
    io_service_t dp=IOServiceGetMatchingService(kIOMainPortDefault,IOServiceMatching("Sm8750Dp"));
    if(!dp)return nil;
    id mode=CFBridgingRelease(IORegistryEntryCreateCFProperty(dp,CFSTR("Y700DPOutput"),NULL,0));
    IOObjectRelease(dp);
    return [mode isKindOfClass:[NSString class]] && [mode length]>0 && [mode length]<96 ? mode:nil;
}

// Keep kCGConfigureForAppOnly in a separate process. Disabling the
// preference or quitting the menu app releases just this configuration.
static pid_t y7Parent;
static int y7SessionReady(void) {
    @autoreleasepool {
        NSDictionary *s=CFBridgingRelease(CGSessionCopyCurrentDictionary());
        return [s[(__bridge NSString *)kCGSessionOnConsoleKey] boolValue] &&
               [s[@"kCGSessionLoginDoneKey"] boolValue] &&
               ![s[@"CGSSessionScreenIsLocked"] boolValue];
    }
}
static int y7Ready(void) {return y7Parent>1 && getppid()==y7Parent && y7SessionReady();}
static void y7Settle(void) { [NSThread sleepForTimeInterval:0.25]; }
static void y7Hold(void) { [NSThread sleepForTimeInterval:1.0]; }
static int y7HasSignal(void) { @autoreleasepool { return y7DPOutput()!=nil; } }
static int y7MirrorMain(void) {
    y7Parent=getppid();
    return y7HoldPanel(y7Ready,y7HasSignal,y7Settle,y7Hold);
}

// Only the main queue owns the following state. Wait for the existing
// mirror group instead of attempting to construct one from a hotplug.
static NSTask *y7Task;
static Y7Attempt y7Attempt;
static BOOL y7Stopped,y7Scheduled;
static unsigned y7Retries,y7Probes;
static NSString *const y7OptOut=@"Y700DisablePanelSource";
static BOOL y7PreferPanel(void) {
    return ![NSUserDefaults.standardUserDefaults boolForKey:y7OptOut];
}
static void y7ScheduleMirror(void);
static void y7CheckMirror(void);
static void y7QueueCheck(unsigned ms) {
    if(y7Stopped || y7Scheduled)return;
    y7Scheduled=YES;
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW,(int64_t)ms*NSEC_PER_MSEC),
                   dispatch_get_main_queue(), ^{
        y7Scheduled=NO;
        y7CheckMirror();
    });
}
static void y7CheckMirror(void) {
    if(y7Stopped)return;
    if(!y7PreferPanel()){
        if(y7Task.running)[y7Task terminate];
        y7Attempt=(Y7Attempt){0,0};
        y7Retries=0;
        return;
    }
    if(y7Task.running)return;
    Y7Pair pair=y7MirrorPair();
    if(!pair.panel || pair.panelSource){
        // A failed mode switch can simulate a disconnect. Let the helper
        // debounce it before clearing a rejected attempt on real unplug.
        if(y7Attempt.external && !CGDisplayIsOnline(y7Attempt.external)){
            y7Attempt=(Y7Attempt){0,0};
            y7Retries=0;
        }
        if(!pair.panel && y7Probes){--y7Probes;y7QueueCheck(1000);}
        return;
    }
    int signal=y7HasSignal();
    if(!signal || !y7SessionReady()){
        // Covers unlock even if the normal status-bar timers are disabled.
        // Do not poll virtual mirrors with no physical DP signal forever.
        if(signal)y7QueueCheck(3000);
        else if(y7Probes){--y7Probes;y7QueueCheck(1000);}
        return;
    }
    if(!y7ShouldStart(&y7Attempt,pair,1,0))return;
    NSTask *task=[NSTask new];
    task.executableURL=NSBundle.mainBundle.executableURL;
    task.arguments=@[@"--y700-panel-source"];
    task.terminationHandler=^(NSTask *finished) {
        dispatch_async(dispatch_get_main_queue(), ^{
            if(finished!=y7Task || y7Stopped)return;
            if(finished.terminationReason==NSTaskTerminationReasonExit){
                int code=finished.terminationStatus;
                if(code==0 || code==1 || code==3){
                    y7Attempt=(Y7Attempt){0,0};
                    y7Retries=0;
                } else if(code==2 && !y7Retries){
                    y7Attempt=(Y7Attempt){0,0};
                    y7Retries=1;
                }
            }
            // Never loop after a rejected or ineffective configuration.
            y7ScheduleMirror();
        });
    };
    if(task.executableURL && [task launchAndReturnError:NULL])y7Task=task;
    else if(!y7Retries){
        y7Retries=1;
        y7Attempt=(Y7Attempt){0,0};
        y7QueueCheck(1500);
    }
}
static void y7ScheduleMirror(void) {
    // Coalesce, without postponing a pending check on every notification.
    // No periodic polling with the panel alone after the hotplug settles.
    y7Probes=8;
    y7QueueCheck(250);
}
static void y7DisplayChanged(CGDirectDisplayID display,CGDisplayChangeSummaryFlags flags,void *context) {
    (void)display;
    (void)context;
    if(flags&kCGDisplayBeginConfigurationFlag)return;
    dispatch_async(dispatch_get_main_queue(), ^{ y7ScheduleMirror(); });
}
static void y7StartMonitoring(void) {
    CGDisplayRegisterReconfigurationCallback(y7DisplayChanged,NULL);
    y7ScheduleMirror();
}
static void y7StopMonitoring(void) {
    y7Stopped=YES;
    CGDisplayRemoveReconfigurationCallback(y7DisplayChanged,NULL);
    if(y7Task.running)[y7Task terminate];
}
static NSString *y7MirrorStatus(void) {
    if(!y7PreferPanel())return L(@"touch.off");
    Y7Pair pair=y7MirrorPair();
    if(pair.panelSource)return L(@"touch.already");
    if(y7Task.running)return L(@"touch.running");
    if(!pair.panel)return L(@"touch.idle");
    if(y7Attempt.external==pair.external)return L(@"touch.denied");
    return L(@"touch.running");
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
            y7MirrorStatus(),y7TouchStatus(),y7CursorStatus(),L(@"touch.note")];
}
