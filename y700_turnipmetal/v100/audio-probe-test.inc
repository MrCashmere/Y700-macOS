// SPDX-License-Identifier: GPL-2.0-only
static void prepare(unsigned at) {
  operations=restored=burstFinished=offCount=probeReads=softResets=presets=0;
  failAt=at;
}
int main(){
  // 4 mapped pins, 6 silicon IDs, 6 reset and 6 preset actions = 22.
  for(unsigned previous=0;previous<=12;++previous) for(unsigned fail=0;fail<=22;++fail){
    identified=previous;prepare(fail);
    const bool ok=ampsProbe();
    assert(ok==(fail==0) && identified==(ok?6u:0u));
    assert(burstFinished==1 && restored==(ok?0u:4u));
    assert(offCount==unsigned(fail>10));
    if(ok)assert(probeReads==6 && softResets==6 && presets==6);
    // An immediately retried probe must not inherit stale counts.
    prepare(0);assert(ampsProbe()&&identified==6&&operations==22);
  }
  std::puts("FC AW88261 actual probe body: 299 failure/prior-state cases + 299 immediate retries PASS");
}
