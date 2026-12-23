// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#pragma once

extern "C" void y700_touch_sample(unsigned *);

namespace {
int touchStatusRead(struct sysctl_oid *,void *,int,struct sysctl_req *req) {
    if(req->newptr)return EPERM;
    // Counters may grow between the size query and the actual read.
    char line[128];
    if(!req->oldptr)return SYSCTL_OUT(req,nullptr,sizeof line);
    unsigned s[7];
    y700_touch_sample(s);
    const int n=snprintf(line,sizeof line,
        "direct %u keyboard %u filtered %u enabled %u mirror %u rotation %u axes %u",
        s[0],s[1],s[2],s[3],s[4],s[5],s[6]);
    if(n<0 || size_t(n)>=sizeof line)return EIO;
    return SYSCTL_OUT(req,line,size_t(n)+1);
}

// Called once by y700_controls under its existing registration guard.
void registerTouchStatus() {
    static struct sysctl_oid oid;
    oid.oid_parent=&sysctl__machdep_children;
    oid.oid_number=OID_AUTO;
    oid.oid_kind=int(CTLTYPE_STRING|CTLFLAG_RD|CTLFLAG_LOCKED|CTLFLAG_OID2);
    oid.oid_name="y700_touch_path";
    oid.oid_handler=touchStatusRead;
    oid.oid_fmt="A";
    oid.oid_descr="Touch starts, active keyboard and viewport leases, last viewport rotation and axes";
    oid.oid_version=SYSCTL_OID_VERSION;
    sysctl_register_oid(&oid);
}
}
