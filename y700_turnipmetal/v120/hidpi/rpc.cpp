// SPDX-License-Identifier: LicenseRef-MITNC-1.1
#include "DpExt.h"
#include <cassert>
#include <cstring>
#include <cstdio>
struct Symbol {const char* n;bool isEqualTo(const char* s){return !std::strcmp(n,s);}};
struct Sm8750PortEvent {unsigned sequence=0;};
namespace y700dp {bool route(bool v){return v;}}
struct RPC {
  bool ready=true,awake=true,pending=false,online=true,current=true,snapshot=true;
  unsigned lock=0,fcPreferred=1001,seq=19;
  struct Reports {bool reset=false,port=true;unsigned sequence=19;} reports;
  struct Menu {erhaidpext::Catalog live{};bool busy=false;bool changing(){return busy;}} menu;
  enum {kIOReturnSuccess,kIOReturnNotReady,kIOReturnBadArgument};
  int y700_dp_current(){return current;}
  int y700_dp_snapshot(Sm8750PortEvent* o){o->sequence=seq;return snapshot;}
  void IOLockLock(unsigned){assert(!lock++);}void IOLockUnlock(unsigned){assert(lock--==1);}
  int call(Symbol* name,void*a,void*b,void*c,void*d){
#include "read.inc"
    return -1;
  }
};
int main(){
  unsigned states=0;
  for(unsigned k=0;k<15;k++){
    RPC r;r.menu.live.count=2;r.menu.live.items[0].id=1000;r.menu.live.items[1].id=1001;
    r.menu.live.activeId=1000;r.menu.live.generation=7;
    uintptr_t id=1000,gen=7;uint32_t got=0;
    Symbol s{"Y700DpPreferred"};
    switch(k){case 1:r.ready=false;break;case 2:r.awake=false;break;case 3:r.pending=true;break;case 4:r.reports.reset=true;break;
      case 5:r.reports.port=false;break;case 6:r.menu.busy=true;break;case 7:r.online=false;break;case 8:gen++;break;case 9:id++;break;
      case 10:r.snapshot=false;break;case 11:r.seq++;break;case 12:r.current=false;break;case 13:r.fcPreferred=0;break;
      case 14:r.menu.live.count=1;break;}
    int status=r.call(&s,(void*)id,(void*)gen,&got,nullptr);assert(status==(k?RPC::kIOReturnNotReady:RPC::kIOReturnSuccess));
    assert(got==(k?0u:1001u) && !r.lock);++states;
    if(k==0){assert(r.call(&s,(void*)id,(void*)gen,nullptr,nullptr)==RPC::kIOReturnBadArgument);
      s.n="Y700DpModeActive";assert(r.call(&s,(void*)id,(void*)gen,&got,nullptr)==RPC::kIOReturnBadArgument);
      assert(r.call(&s,(void*)id,(void*)gen,nullptr,nullptr)==RPC::kIOReturnSuccess);}
  }
  std::printf("PASS %u route/generation states, preferred and legacy operations\n",states);
}
