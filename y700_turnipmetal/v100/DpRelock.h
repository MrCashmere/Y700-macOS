// SPDX-License-Identifier: LicenseRef-MITNC-1.0
// FC worker-only bounded link recovery, reviewed against the OnePlus 1.0
// DpHotplug settle policy. Topology/cable generations stay FC-owned.
#pragma once
namespace y700::dp {
struct IrqSample {
  bool answered=false,present=false,healthy=false,changed=false,unsupported=false;
};
// A dock can briefly lose lock while switching modes. Never treat a new
// topology as the old sink; it must go through FC's drain/reprobe transaction.
template<class Read,class Current,class Sleep>
bool waitStable(Read read,Current current,Sleep sleep) {
  for(unsigned elapsed=0;;elapsed+=100){
    if(!current())return false;
    const auto sample=read();
    if(!current() || sample.changed || sample.unsupported)return false;
    if(sample.answered && sample.present && sample.healthy)return true;
    const unsigned maxMs=sample.answered && sample.present ? 200 : 1500;
    if(elapsed>=maxMs)return false;
    sleep(100);
  }
}
}
