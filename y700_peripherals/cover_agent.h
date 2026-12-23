// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include <sys/sysctl.h>
#import <IOKit/pwr_mgt/IOPMLib.h>

// The kernel blanks only the built-in lamp. Let WindowServer run its usual
// display-sleep policy on an active, single-panel console.
static void y700CoverTick(void) {
    static int previous=-1, requested=0, attempts=0, observed=-1;
    int closed=0;
    size_t len=sizeof closed;
    if(sysctlbyname("machdep.y700_lid",&closed,&len,NULL,0) ||
       len!=sizeof closed || (!closed && previous==0))return;
    if(observed!=closed){attempts=0;observed=closed;}
    // On a cover-open request the built-in display may still be asleep
    // and missing from the active display list. Do not wait for that very
    // display to wake before telling WindowServer about the open.
    if(!closed){
        if(requested){
            IOPMAssertionID assertion=kIOPMNullAssertionID;
            if(IOPMAssertionDeclareUserActivity(CFSTR("Y700 smart cover opened"),
                 kIOPMUserActiveLocal,&assertion)!=kIOReturnSuccess && ++attempts<3)return;
        }
        requested=0;
        previous=0;
        return;
    }
    if(previous==1 || attempts>=3)return;
    unsigned d=panelDisplay();
    if(!d || !CGDisplayIsBuiltin(d) || boardSession()==UNKNOWN)return;
    CGDirectDisplayID ids[2];
    uint32_t count=0;
    if(CGGetOnlineDisplayList(2,ids,&count) || !count)return;
    previous=1;
    if(!CGDisplayIsAsleep(d) && count==1 && ids[0]==d){
        char *args[]={"/usr/bin/pmset","displaysleepnow",NULL};
        requested=runOnce(args);
        if(!requested && ++attempts<3)previous=-1;
    }
}
