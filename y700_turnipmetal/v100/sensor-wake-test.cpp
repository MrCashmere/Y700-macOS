// SPDX-License-Identifier: LicenseRef-MITNC-1.0
// Real generated FC notification functions tested through upstream IOKit fixture.
#include "display_follow_fixture.h"
#include "FcSensorWake.h"
#include <cassert>
#include <cstdio>
static unsigned wakes=0;
static uint32_t gMainEvents=0;
static constexpr uint32_t kEvConditions=1;
static void wake(uint32_t *p,uint32_t n){assert(p==&gMainEvents&&n==kEvConditions);++wakes;}
#include "actual-sensor-watch.inc"
int main(){
    host_iokit::reset();
    Watched display{"NativeGopDisplay",false},keyboard{"ErhaiKeyboard",true};
    assert(display.discovery.due(0)&&keyboard.discovery.due(0));
    beginConditionDiscovery(display);beginConditionDiscovery(keyboard);
    assert(display.discoveryNotifier&&keyboard.discoveryNotifier&&wakes==0);
    assert(!display.discovery.due(1)&&!keyboard.discovery.due(1));
    auto *p=new IOService("NativeGopDisplay");
    auto *k=new IOService("ErhaiKeyboard");
    host_iokit::publishService(p);
    assert(wakes==1&&display.discovery.due(1)&&!keyboard.discovery.due(1));
    host_iokit::publishService(k);
    assert(wakes==2&&keyboard.discovery.due(2));
    // Existing worker adopts a matching service; the temporary discoverer
    // must stop observing further publications, leaving property interests.
    display.interest=p->registerInterest(gIOGeneralInterest,conditionChanged,&display,nullptr);
    keyboard.interest=k->registerInterest(gIOGeneralInterest,conditionChanged,&keyboard,nullptr);
    finishConditionDiscovery(display);finishConditionDiscovery(keyboard);
    assert(!display.discoveryNotifier&&!keyboard.discoveryNotifier);
    k->messagePropertyChange("erhai-keyboard-hall");assert(wakes==2);
    k->messagePropertyChange("erhai-keyboard-attached");assert(wakes==3);
    k->messagePropertyChange("CoverConnected");assert(wakes==4);
    k->messagePropertyChange(nullptr);assert(wakes==5);
    p->messagePropertyChange("sm8750-display-power");assert(wakes==6);
    auto *dup=new IOService("ErhaiKeyboard");
    host_iokit::publishService(dup);assert(wakes==6);
    display.interest->remove();keyboard.interest->remove();
    p->release();k->release();dup->release();
    assert(host_iokit::liveNotifiers==0&&host_iokit::liveObjects==0);
    host_iokit::reset();
    // A failed notification never disables the original bounded fallback.
    Watched fallback{"ErhaiKeyboard",true};
    host_iokit::failMatching=true;beginConditionDiscovery(fallback);assert(!fallback.discoveryNotifier);
    uint64_t now=0;
    for(unsigned i=1;i<=61;++i){
        assert(fallback.discovery.due(now));
        const uint64_t delta=i<60?2000:30000;
        assert(!fallback.discovery.due(now+delta-1));
        now+=delta;
    }
    assert(fallback.discovery.due(0)); // clock retreat
    fallback.discovery.published();fallback.discovery.published();
    assert(fallback.discovery.due(1)&&!fallback.discovery.due(2));
    assert(fallback.discovery.due(UINT64_MAX-2)&&fallback.discovery.next==UINT64_MAX);
    assert(!fallback.discovery.due(UINT64_MAX-1));
    // A publication between scheduler passes can wake even a long backstop.
    fallback.discovery.published();assert(fallback.discovery.due(UINT64_MAX-1));
    assert(fallback.discovery.due(4));
    assert(!fc_sensor::neededKeyboardProperty("erhai-keyboard-attached-extra"));
    printf("FC source discovery/retire, exact property wake, notification failure fallback 61 deadlines and clock retreat PASS\n");
}
