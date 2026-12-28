// SPDX-License-Identifier: LicenseRef-MITNC-1.0
static void testFcIrqRelock() {
  DpHotplug port;
  HotplugSink sink{{{kDpHbr2Khz,2}}};
  sink.caps[5]=0x15;sink.caps[7]=2;sink.sinkCount=1;
  sink.edid=wireEdid({baseBlock(k1080p60)});
  CHECK(port.hpd(sink,true,false,2)==Hotplug::Active);
  unsigned now=0;bool current=true;
  auto wait=[&](auto step){
    return y700::dp::waitStable([&]{step();return port.relockSample(sink);},
      [&]{return current;},[&](unsigned ms){CHECK(ms==100);now+=ms;});};
  CHECK(wait([&]{}) && now==0);
  // Every allowed dock-loss duration including the exact 1.5s boundary.
  for(unsigned duration=0;duration<=1600;duration+=100){
    now=0;sink.irqStatus=kEqOk;sink.irqReply=Aux::Ack;current=true;
    CHECK(wait([&]{sink.sinkCount=now>=duration?1:0;})==(duration<=1500));
    CHECK(now==(duration<=1500?duration:1500));
  }
  sink.sinkCount=1;now=0;
  CHECK(!wait([&]{sink.irqStatus={};})&&now==200);
  for(unsigned duration=0;duration<=300;duration+=100){
    now=0;CHECK(wait([&]{sink.irqStatus=now>=duration?kEqOk:StatusBytes{};})==(duration<=200));
    CHECK(now==(duration<=200?duration:200));
  }
  // A topology change, MST/multiple-sink or stale epoch is not a relock.
  now=0;sink.irqStatus=kEqOk;sink.irqStatus[2]|=0x40;
  CHECK(!wait([&]{})&&now==0);
  sink.irqStatus=kEqOk;sink.sinkCount=2;
  CHECK(!wait([&]{})&&now==0);
  sink.sinkCount=1;current=false;const unsigned reads=sink.irqReads;
  CHECK(!wait([&]{CHECK(false);})&&sink.irqReads==reads);
  current=true;sink.irqReply=Aux::Timeout;now=0;
  CHECK(!y700::dp::waitStable([&]{return port.relockSample(sink);},
    [&]{return current;},[&](unsigned ms){now+=ms;current=false;})&&now==100);
  current=true;sink.irqReply=Aux::Ack;
  CHECK(!wait([&]{current=false;})&&now==100);
  CHECK(sink.starts==1&&sink.teardowns==0); // no retrain/stop within the helper
  CHECK(port.hpd(sink,false,false,0)==Hotplug::Disconnected);
  std::puts("FC DP actual IRQ status: relock/gone boundary, topology and generation refusal PASS");
}
