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
static int boardUpdate(CGDirectDisplayID d,enum Session state,int angle) {
    uint64_t word=Y7_TAG;
    if((state==DESKTOP || state==LOCKED) && angle==270 && gTouch.service){
        long pen=-1;
        if(readNumber(gTouch.service,"ErhaiPenType",&pen) && pen==0)
            word=y7read(d);
    }
    if(word!=Y7_TAG){
        // A board engineering override for comparison on different system
        // builds. No preference or manual configuration needed by default.
        Boolean valid=false;
        CFPreferencesAppSynchronize(CFSTR(APP));
        CFIndex mode=CFPreferencesGetAppIntegerValue(CFSTR("Y700PointerMode"),CFSTR(APP),&valid);
        if(!valid || mode<0 || mode>8)mode=0;
        word=panelRequest(word,nativePanelRunning(),(int)mode);
    }
    return word==Y7_TAG ? y7publish(d,0) : y7sendbounds(word);
}
static int boardLoop(void){
    if(getuid()<500)return 0;
    char previous[1024]={0};
    const char *home=getenv("HOME");
    if(home)snprintf(previous,sizeof(previous),"%s/Library/LaunchAgents/local.y700.LockKeyboard.plist",home);
    Switch state={0};
    int old=-1,mapped=-1,touchAngle=-1;
    for(;;) @autoreleasepool {
        unsigned d=panelDisplay();
        int prior=previous[0] && !access(previous,F_OK);
        int asleep=d && CGDisplayIsAsleep(d);
        enum Session session=prior || !d || !CGDisplayIsBuiltin(d) ? UNKNOWN : asleep ? ASLEEP : boardSession();
        int angle=session==UNKNOWN || asleep ? -1:degreesShown(d);
        if(!gTouch.service)touchAngle=-1;
        else if(angle>=0 && angle!=touchAngle && pushTouch(angle))touchAngle=angle;
        if(prior!=old){
            note("Y700 built-in panel policy %s",prior?"inactive (previous agent installed)":"active");
            old=prior;
        }
        int tracking=prior?y7sendbounds(Y7_TAG):boardUpdate(d,session,angle);
        if(mapped!=tracking){
            note("Y700 panel conversion %s",tracking?"on":"off");
            mapped=tracking;
        }
        switch(step(&state,session,d,angle)){
            case TO_PORTRAIT:
                // Keep landscape on lock screen instead of rotating to 0 deg portrait.
                state.handled=1;
                state.original=0;
                state.attempts=0;
                if(boardSession()==LOCKED)nativeOnce(d);
                break;
            case SHOW_NATIVE:if(boardSession()==LOCKED)nativeOnce(d);break;
            case RESTORE:if(boardSession()==DESKTOP)setOnce(state.original,0);break;
            case IDLE:break;
        }
        CFRunLoopRunInMode(kCFRunLoopDefaultMode,tracking?.18:prior||asleep?.8:.4,false);
    }
}
