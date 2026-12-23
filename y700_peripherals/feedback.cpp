// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include <sys/types.h>
#include <sys/errno.h>
#include <sys/sysctl.h>
#include <kern/thread_call.h>
#include <libkern/libkern.h>
SYSCTL_DECL(_machdep);
#include "touch_status.h"
extern "C" int y700_pulse(unsigned);
namespace {
sysctl_oid cover,feedback,status;
thread_call_t call;
int lid,registered,enabled,busy,result;

void pulse(thread_call_param_t,thread_call_param_t) {
    int m=__atomic_load_n(&busy,__ATOMIC_ACQUIRE);
    int r=(m && !__atomic_load_n(&lid,__ATOMIC_ACQUIRE) && y700_pulse(unsigned(m))) ? m:-m;
    __atomic_store_n(&result,r,__ATOMIC_RELEASE);
    __atomic_store_n(&busy,0,__ATOMIC_RELEASE);
}
int schedule(int mask) {
    if(!call)return ENXIO;
    int idle=0;
    if(__atomic_load_n(&lid,__ATOMIC_ACQUIRE) ||
        !__atomic_compare_exchange_n(&busy,&idle,mask,false,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE))return EBUSY;
    thread_call_enter(call);
    return 0;
}
int control(struct sysctl_oid *oid,void *,int,struct sysctl_req *req) {
    int v=__atomic_load_n(oid==&cover?&lid:oid==&status?&result:&enabled,__ATOMIC_ACQUIRE);
    int err=sysctl_handle_int(oid,&v,0,req);
    if(err || !req->newptr)return err;
    if(oid!=&feedback)return EPERM;
    if(v>=1 && v<=3)return schedule(v);
    if(v!=0 && v!=4)return EINVAL;
    __atomic_store_n(&enabled,v,__ATOMIC_RELEASE);
    return 0;
}
void publish(sysctl_oid &o,const char *name,const char *descr) {
    o.oid_parent=&sysctl__machdep_children;
    o.oid_number=OID_AUTO;
    o.oid_kind=int(CTLTYPE_INT|CTLFLAG_LOCKED|CTLFLAG_OID2|(&o==&feedback?CTLFLAG_RW:CTLFLAG_RD));
    o.oid_name=name;
    o.oid_handler=control;
    o.oid_fmt="I";
    o.oid_descr=descr;
    o.oid_version=SYSCTL_OID_VERSION;
    sysctl_register_oid(&o);
}
}
extern "C" void y700_touch_lid(int closed){ __atomic_store_n(&lid,!!closed,__ATOMIC_RELEASE); }
extern "C" int y700_covered(void){ return __atomic_load_n(&lid,__ATOMIC_ACQUIRE); }
extern "C" void y700_feedback(void) {
    if(__atomic_load_n(&enabled,__ATOMIC_ACQUIRE))schedule(3);
}
extern "C" void y700_controls(void) {
    if(__atomic_exchange_n(&registered,1,__ATOMIC_ACQ_REL))return;
    call=thread_call_allocate_with_options(pulse,nullptr,THREAD_CALL_PRIORITY_KERNEL,THREAD_CALL_OPTIONS_ONCE);
    publish(cover,"y700_lid","Built-in panel covered");
    publish(status,"y700_haptic_result","Last finished AW86937 mask, negative on failure");
    publish(feedback,"y700_haptic","0 disable keyboard, 1/2/3 pulse, 4 enable keyboard");
    registerTouchStatus();
}
