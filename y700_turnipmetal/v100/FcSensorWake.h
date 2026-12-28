// SPDX-License-Identifier: BSD-2-Clause-Patent
// FC local discovery cadence and selective wake policy, inspired by the
// released OnePlus v1.0.0 SensorsWatch.h notification-based design
// 4c19514fc7847b5dd0d81e6828c0347e28923fb3.
// This does not replace the FC sensor guard, ABI, scalar ALS or polling backstop.
#pragma once
#include <stdint.h>
namespace fc_sensor {
struct Discovery {
    volatile uint32_t publication=0;
    uint64_t next=0,last=0;
    unsigned attempts=0;
    void published(){__atomic_store_n(&publication,1u,__ATOMIC_RELEASE);}
    bool due(uint64_t now) {
        const bool notified=__atomic_exchange_n(&publication,0u,__ATOMIC_ACQ_REL)!=0;
        if(now<last)next=0;
        last=now;
        if(!notified && now<next)return false;
        if(attempts<60)++attempts;
        const uint64_t interval=attempts<60 ? 2000u : 30000u;
        next=now>UINT64_MAX-interval?UINT64_MAX:now+interval;
        return true;
    }
};
inline bool keyIs(const char *a,const char *b) {
    while(*a && *a==*b){++a;++b;}
    return *a==*b;
}
inline bool neededKeyboardProperty(const void *arg) {
    if(!arg)return true;
    const char *name=static_cast<const char*>(arg);
    return keyIs(name,"erhai-keyboard-attached")||keyIs(name,"CoverConnected");
}
}
