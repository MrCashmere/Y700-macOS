// SPDX-License-Identifier: LicenseRef-MITNC-1.1
// Included by the native dp_d0_host fixture, so the input is real EDID/AUX
// parser, training, FC filter, then FC Menu, not a catalog built by this test.
#include "Frame.h"
struct FcRequest {
  y700dp::Menu& menu; bool ready=true; unsigned posted=0;
  bool connection(unsigned g){return menu.live.generation==g;}
  bool fc8Ready(){return ready;}
  bool active(unsigned g,unsigned id){return connection(g) && !menu.changing() && menu.live.activeId==id;}
  bool queuePhysical(unsigned g,unsigned id){++posted;return menu.queue(g,id);}
};
static void fcTrainedChoice(){
  using fc120dp::Choice;
  for (auto wanted : {k1440p60,k4k60Rb}) {
    HotplugSink sink{{{kDpHbr2Khz,4}},{{kDpHbr2Khz,4}}};
    auto wire=multiBlockEdid();auto descriptor=wireDtd(wanted);
    std::copy_n(descriptor.begin(),18,wire.begin()+54);seal(wire.data());sink.edid=wire;
    DpHotplug port;y700dp::Menu menu;FcRequest owner{menu};
    CHECK(port.hpd(sink,true,false,4)==Hotplug::Active);
    erhaidpext::Catalog c{};CHECK(y700dp::catalog(c,port.modes(),port.probe().active));
    menu.finish(c,true);const auto gen=menu.live.generation,n=port.preferredId();
    CHECK(n!=menu.live.activeId && n && menu.live.find(n));
    const uint32_t logical=n | (wanted.hActive<3840?y700v120::Double:0);
    owner.ready=false;
    if(wanted.hActive<3840)CHECK(fc120dp::choose(owner,menu.live,gen,n,logical)==Choice::Refused && owner.posted==0);
    owner.ready=true;
    CHECK(fc120dp::choose(owner,menu.live,gen,n,logical)==Choice::PhysicalQueued && owner.posted==1);
    const auto requested=menu.begin(false);CHECK(requested.id==n && !(requested.id&y700v120::Double));
    port.hpd(sink,false,false,0);port.requested=requested;
    CHECK(port.hpd(sink,true,false,4)==Hotplug::Active && port.probe().active==n);
    CHECK(y700dp::catalog(c,port.modes(),port.probe().active));menu.finish(c,false);
    CHECK(fc120dp::choose(owner,menu.live,menu.live.generation,n,logical)==Choice::AlreadyPhysical && owner.posted==1);
    auto limit=y700v120::sourceLimit(menu.live,menu.live.generation,port.preferredId(),true);
    CHECK(limit.w==(wanted.hActive<3840?5119u:6400u) && limit.h==(wanted.hActive<3840?2880u:3600u));
    CHECK(port.hpd(sink,false,false,0)==Hotplug::Disconnected);
    const auto old=menu.live.generation;c={};menu.finish(c,true);
    CHECK(fc120dp::choose(owner,menu.live,old,n,logical)==Choice::Stale && owner.posted==1);
  }
  std::puts("PASS FC EDID -> trained menu -> physical-only selection -> HiDPI sizing and stale-old-lease refusal");
}
