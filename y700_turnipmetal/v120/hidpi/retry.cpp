// SPDX-License-Identifier: LicenseRef-MITNC-1.1
#include <cassert>
#include <cstdint>
#include <cstdio>
struct Case {
  void* base=this;void* cursor=nullptr;bool scaled=true,covered=true,success=false;
  int o=0,onPanel=0,fLinearContent=3,fPanel=4,tries=0,calls=0;bool fUnfinished=true;
  struct Image {bool tiled()const{return true;}};
  Image y700Image(void*){return {};}
  bool extCompressed(void*,void*,int,int){++calls;return success;}
  void submit(){++tries;
#include "refusal.inc"
  }
};
int main(){
  Case rejected;for(unsigned i=0;i<1000 && rejected.fUnfinished;i++)rejected.submit();
  assert(rejected.tries==(OLD?1000:1) && !rejected.calls);
  Case fence;fence.scaled=false;fence.covered=false;fence.submit();assert(fence.fUnfinished&&!fence.calls);
  fence.covered=true;fence.submit();assert(fence.fUnfinished&&fence.calls==1);
  fence.success=true;fence.submit();assert(!fence.fUnfinished&&fence.calls==2);
  rejected.scaled=false;rejected.success=true;rejected.submit();assert(!rejected.fUnfinished&&rejected.calls==1);
  std::printf("PASS unchanged scaled-UBWC retry tags %u/1000; fenced, transient, replacement controls pass\n",unsigned(rejected.tries-1));
}
