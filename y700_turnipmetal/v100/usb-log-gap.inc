// SPDX-License-Identifier: LicenseRef-MITNC-1.0
static void testFcGapAndClockReset(){
  constexpr uint32_t cap=65536;
  constexpr uint64_t gap=LogCursor::kGapUs+1;
  {
    Ring r(cap);r.write(2000);LogCursor c;c.init(cap,r.start,r.size,0);
    for(unsigned i=0;i<52;++i)r.write(1000);
    c.sync(r.start,r.size,gap);
    CHECK(c.written==54000 && c.backSteps==0);
    c.open(true);c.sync(r.start,r.size,gap+1500);
    Host h;h.pump(c,r);CHECK(h.got.size()==54000&&h.inOrderFrom(0));
  }
  {
    // A writer can be preempted after its copy and publish a stale partial
    // header after the >2s reader gap. That is not a physically possible wrap.
    Ring r(cap);r.write(1800);
    const auto late=r.reserve(100),next=r.reserve(100);
    r.copy(late);r.copy(next);r.header(next);
    LogCursor c;c.init(cap,r.start,r.size,0);c.open(true);
    r.header(late);c.sync(r.start,r.size,gap);
    c.sync(r.start,r.size,gap+1500);
    CHECK(c.written==2000&&c.backSteps>0&&c.lost==0);
    Host h;h.pump(c,r);CHECK(h.got.size()==2000&&h.inOrderFrom(0));
    // start and size are separate volatile reads; don't invent writes from
    // an incoherent pair while the ring is demonstrably not full.
    c.sync(2100,2000,gap+3000);c.sync(2000,2100,gap+4500);
    CHECK(c.written==2000);
    r.write(100);c.sync(r.start,r.size,gap+6000);c.sync(r.start,r.size,gap+7500);
    h.pump(c,r);CHECK(c.written==2100&&h.got.size()==2100&&h.inOrderFrom(0));
  }
  {
    Ring r(cap);r.write(cap+2000);
    LogCursor c;c.init(cap,r.start,r.size,0);
    // A stale header from before the first full ring cannot move a full reader.
    c.sync(1900,1900,gap);CHECK(c.written==cap&&c.backSteps==1);
    r.write(100);c.sync(r.start,r.size,gap+1500);CHECK(c.written==cap+100);
  }
  {
    Ring r(cap);r.write(2000);LogCursor c;c.init(cap,r.start,r.size,0);
    for(unsigned i=0;i<200;++i)r.write(1000);
    c.sync(r.start,r.size,gap);c.open(true);c.sync(r.start,r.size,gap+1500);
    Host h;h.pump(c,r);CHECK(h.got.size()==cap-c.margin());
    CHECK(h.inOrderFrom(r.total-h.got.size())&&c.lost==0);
  }
  {
    Ring r(cap);r.write(cap+5000);LogCursor c;c.init(cap,r.start,r.size,0);c.open(false);
    for(unsigned i=0;i<64;++i)r.write(1000);
    c.sync(r.start,r.size,gap);c.sync(r.start,r.size,gap+1500);
    Host h;h.pump(c,r);CHECK(h.got.size()==cap-c.margin());
    CHECK(h.inOrderFrom(r.total-h.got.size())&&c.lost==64000-h.got.size());
    const auto written=c.written;
    // An equal index after an unknown gap does not justify inventing a lap.
    c.sync(r.start,r.size,gap*2+2000);CHECK(c.written==written);
  }
  {
    Ring r(cap);r.write(100);LogCursor c;c.init(cap,r.start,r.size,3000);c.open(false);
    r.write(100);c.sync(r.start,r.size,3500);CHECK(c.written==200&&c.readable()==0);
    c.sync(r.start,r.size,10); // clock retreated: no unsigned huge gap or premature settle
    CHECK(c.written==200&&c.readable()==0);
    c.sync(r.start,r.size,1009);CHECK(c.readable()==0);
    c.sync(r.start,r.size,1010);CHECK(c.readable()==100);
    Host h;h.pump(c,r);CHECK(h.got.size()==100&&h.inOrderFrom(100));
  }
  if(!failures) std::puts("FC USB log cursor: long gap, partial stale/torn rejection, unseen laps, resume and monotonic clock retreat PASS");
}
