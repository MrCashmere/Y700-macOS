// SPDX-License-Identifier: BSD-2-Clause-Patent
#include <sys/sysctl.h>
#import <IOKit/pwr_mgt/IOPMLib.h>

// The kernel blanks only the built-in lamp. Let WindowServer run its usual
// display-sleep policy on an active, single-panel console.
static void y700CoverTick(void) {
    static int previous=-1, requested=0;
    int closed=0;
    size_t len=sizeof closed;
    if(sysctlbyname("machdep.y700_lid",&closed,&len,NULL,0) ||
       len!=sizeof closed || previous==closed)return;
    unsigned d=panelDisplay();
    if(!d || !CGDisplayIsBuiltin(d) || boardSession()==UNKNOWN)return;
    previous=closed;
    if(closed){
        CGDirectDisplayID ids[2];
        uint32_t count=0;
        requested=0;
        if(!CGDisplayIsAsleep(d) && !CGGetOnlineDisplayList(2,ids,&count)
             && count==1 && ids[0]==d){
            char *args[]={"/usr/bin/pmset","displaysleepnow",NULL};
            requested=runOnce(args);
        }
    }else if(requested){
        IOPMAssertionID assertion=kIOPMNullAssertionID;
        IOPMAssertionDeclareUserActivity(CFSTR("Y700 smart cover opened"),
            kIOPMUserActiveLocal,&assertion);
        requested=0;
    }
}
