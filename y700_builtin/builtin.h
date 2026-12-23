// SPDX-License-Identifier: BSD-2-Clause-Patent
// TB322FU only: part of the existing sm8750-rotated main loop. No separate
// agent, HID client, accessibility entitlement or posted events.
#include <unistd.h>
#include <spawn.h>
#include <sys/wait.h>
#include <crt_externs.h>
#include "switch.h"
#include "client.h"
#include "PanelState.h"

static int nativePanelRunning(void) {
    NSArray<NSRunningApplication *> *apps=[NSRunningApplication
        runningApplicationsWithBundleIdentifier:@"com.apple.inputmethod.AssistiveControl"];
    for (NSUInteger i=0;i<apps.count;i++){
        NSRunningApplication *p=apps[i];
        if(panelRunning(p.isFinishedLaunching,p.isHidden,p.isTerminated))return 1;
    }
    return 0;
}

static enum Session boardSession(void) {
    CFDictionaryRef s=CGSessionCopyCurrentDictionary();
    if(!s)return UNKNOWN;
    enum Session state=UNKNOWN;
    if(CFDictionaryGetValue(s,kCGSessionOnConsoleKey)==kCFBooleanTrue &&
       CFDictionaryGetValue(s,CFSTR("kCGSessionLoginDoneKey"))==kCFBooleanTrue)
        state=CFDictionaryGetValue(s,CFSTR("CGSSessionScreenIsLocked"))==kCFBooleanTrue ? LOCKED:DESKTOP;
    CFRelease(s);
    return state;
}
static int runOnce(char **args){
    pid_t pid;
    int status;
    return !posix_spawn(&pid,args[0],NULL,NULL,args,*_NSGetEnviron()) &&
           waitpid(pid,&status,0)==pid && WIFEXITED(status) && WEXITSTATUS(status)==0;
}
static void nativeOnce(unsigned d){
    // The existing OSK policy handles external keyboards and Switch Control.
    // After a manual close it may report "already shown" based on the saved
    // setting alone. Start the system job once, without restarting a live one.
    char *args[]={"/opt/erhai/libexec/erhai-osk","--once",NULL};
    if(!runOnce(args))return;
    const CFStringRef domain=CFSTR("com.apple.universalaccess");
    if(!CFPreferencesAppSynchronize(domain))return;
    Boolean valid=false;
    int enabled=CFPreferencesGetAppBooleanValue(CFSTR("virtualKeyboardOnOff"),domain,&valid);
    int sc=CFPreferencesGetAppBooleanValue(CFSTR("switchOnOffKey"),domain,NULL);
    int present=[NSRunningApplication
        runningApplicationsWithBundleIdentifier:@"com.apple.inputmethod.AssistiveControl"].count>0;
    if(!repairLockPanel(boardSession()==LOCKED,!CGDisplayIsAsleep(d),valid,enabled,sc,present))return;
    char target[96];
    snprintf(target,sizeof(target),"gui/%u/com.apple.AssistiveControl",(unsigned)getuid());
    char *launch[]={"/bin/launchctl","kickstart",target,NULL};
    int started=runOnce(launch);
    note("Y700 lock panel start %s",started?"ok":"failed");
}
static int boardUpdate(Y7Layout layout,enum Session state) {
    uint64_t word=Y7_TAG;
    if((state==DESKTOP || state==LOCKED) && y7layoutValid(layout) && gTouch.service){
        long pen=-1;
        if(readNumber(gTouch.service,"ErhaiPenType",&pen) && pen==0)
            word=y7read(layout);
    }
    if(word!=Y7_TAG){
        // A board engineering override for comparison on different system
        // builds. No preference or manual configuration needed by default.
        Boolean valid=false;
        CFPreferencesAppSynchronize(CFSTR(APP));
        CFIndex mode=CFPreferencesGetAppIntegerValue(CFSTR("Y700PointerMode"),CFSTR(APP),&valid);
        if(!valid || mode<0 || mode>8)mode=0;
        word=panelRequestForAngle(word,nativePanelRunning(),(int)mode,layout.angle);
    }
    return y7sendbounds(word);
}
static Switch gBoardState={0};
static int gBoardOld=-1,gBoardMapped=-1,gBoardTouchAngle=-1,gBoardInit=0;
static char gBoardPrevious[1024]={0};

static int boardTick(void){
    if(!gBoardInit){
        const char *home=getenv("HOME");
        if(home)snprintf(gBoardPrevious,sizeof(gBoardPrevious),"%s/Library/LaunchAgents/local.y700.LockKeyboard.plist",home);
        gBoardInit=1;
    }
    unsigned d=panelDisplay();
    int prior=gBoardPrevious[0] && !access(gBoardPrevious,F_OK);
    int asleep=d && CGDisplayIsAsleep(d);
    enum Session session=!d || !CGDisplayIsBuiltin(d) ? UNKNOWN : asleep ? ASLEEP : boardSession();
    int angle=session==UNKNOWN || asleep ? -1:degreesShown(d);
    Y7Layout layout=y7layout(d,angle);
#ifdef Y700_E_NATIVE
    // The upstream-only build keeps E's 270 degree, single-screen ABI.
    unsigned active=0;
    if(angle!=270 || layout.mirrored || layout.left || layout.top ||
       layout.width!=Y7_W || layout.height!=Y7_H ||
       CGGetActiveDisplayList(0,NULL,&active) || active!=1)layout.angle=-1;
#else
    y7sendview(layout);
#endif
    if(prior){session=UNKNOWN;angle=-1;}
    if(!gTouch.service)gBoardTouchAngle=-1;
    else if(angle>=0 && angle!=gBoardTouchAngle && pushTouch(angle))gBoardTouchAngle=angle;
    if(prior!=gBoardOld){
        note("Y700 built-in panel policy %s",prior?"inactive (previous agent installed)":"active");
        gBoardOld=prior;
    }
    int tracking=prior?y7sendbounds(Y7_TAG):boardUpdate(layout,session);
    if(gBoardMapped!=tracking){
        note("Y700 panel conversion %s",tracking?"on":"off");
        gBoardMapped=tracking;
    }
    switch(step(&gBoardState,session,d,angle)){
        case TO_PORTRAIT:
            // Keep landscape on lock screen instead of rotating to 0 deg portrait.
            gBoardState.handled=1;
            gBoardState.original=0;
            gBoardState.attempts=0;
            if(boardSession()==LOCKED)nativeOnce(d);
            break;
        case SHOW_NATIVE:if(boardSession()==LOCKED)nativeOnce(d);break;
        case RESTORE:if(boardSession()==DESKTOP)setOnce(gBoardState.original,0);break;
        case IDLE:break;
    }
    return tracking ? 1 : (prior || asleep ? 2 : 0);
}
static int boardLoop(void){
    if(getuid()<500)return 0;
    for(;;) @autoreleasepool {
        int mode=boardTick();
        CFRunLoopRunInMode(kCFRunLoopDefaultMode,mode==1?.18:mode==2?.8:.4,false);
    }
}
static void boardStartTimer(void){
    if(getuid()<500)return;
    CFRunLoopTimerRef bt=CFRunLoopTimerCreateWithHandler(NULL,CFAbsoluteTimeGetCurrent()+0.25,0.25,0,0,^(CFRunLoopTimerRef t){
        (void)t;
        @autoreleasepool { (void)boardTick(); }
    });
    if(bt)CFRunLoopAddTimer(CFRunLoopGetMain(),bt,kCFRunLoopDefaultMode);
}
