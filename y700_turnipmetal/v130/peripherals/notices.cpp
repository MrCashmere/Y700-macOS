// SPDX-License-Identifier: LicenseRef-MITNC-1.1
#include <cstdio>
#include <deque>
#include <vector>
#include <cstdint>
#include "VideoIrq.h"
#include "vt/VtQueueNotice.h"
static unsigned failures=0;
static void row(unsigned r,const char *group,unsigned a,unsigned b,unsigned c,unsigned d,
                unsigned x,unsigned y,unsigned z,unsigned gotx,unsigned goty,unsigned gotz) {
  const bool pass=x==gotx&&y==goty&&z==gotz;
  failures+=!pass;
  std::printf("{\"round\":%u,\"name\":\"%s/%u/%u/%u/%u\",\"expected\":[%u,%u,%u],\"actual\":[%u,%u,%u],\"status\":\"%s\"}\n",
    r,group,a,b,c,d,x,y,z,gotx,goty,gotz,pass?"PASS":"FAIL");
}
int main(){
 unsigned r=2711;
 // Actual IRQ helper: 2 snapshot states x 5 burst sizes x 5 arrival
 // windows x 2 reader behaviors. Count consumed messages, wake, handled.
 for(unsigned initial=0;initial<2;++initial)for(unsigned size=1;size<=5;++size)
 for(unsigned phase=0;phase<5;++phase)for(unsigned drain=0;drain<2;++drain){
   // phases: before status, after snapshot, inside clear, after clear but
   // before queue read, after queue read (separate IRQ required).
   unsigned queued=initial, consumed=0,wakes=0,clears=0;
   if(phase==0)queued+=size;
   const uint32_t status=queued?4u:0u;
   if(phase==1)queued+=size;
   const bool handled=video_irq::acknowledge(status,4u,[&]{
     if(phase==2)queued+=size;
     ++clears;
   },[&]{
     ++wakes;
     if(phase==3)queued+=size;
     const auto take=drain?queued:(queued?1u:0u);queued-=take;consumed+=take;
     if(phase==4)queued+=size;
   });
   // No post-read burst can be consumed by this notification.
   const unsigned visible=initial+(phase==4?0:size);
   row(r++,"fc-irq-ack",initial,size,phase,drain,
       1u,visible?(drain?visible:1u):0u,unsigned(initial||phase==0),
       wakes*clears,consumed,unsigned(handled));
 }
 // Actual QueueNotice controls retry notification under producer lock.
 // Host driver supplies deterministic queue heads; oracle tracks whether
 // old head has already received a retry and whether new data was accepted.
 for(unsigned depth=1;depth<=5;++depth)for(unsigned budget=0;budget<4;++budget)
 for(unsigned pattern=0;pattern<5;++pattern)for(unsigned outcome=0;outcome<2;++outcome){
   y700v130::QueueNotice notice;
   int slots[16]={}; std::deque<unsigned> queue;
   for(unsigned i=0;i<depth;++i)queue.push_back(i);
   unsigned observed=0,expected=0,attempts=0,accepted=0;
   int announced=-1;
   bool notified=false;
   auto ready=[&] {
     ++attempts;
     const int head=queue.empty()?-1:int(queue.front());
     // Compare against explicit reader-side epoch, not production pointer.
     if(head<0){announced=-1;notified=false;}
     else if(!notified||announced!=head){++expected;announced=head;notified=true;}
     notice.ready(head<0?nullptr:&slots[head],[&]{++observed;});
   };
   auto send=[&]{
     if(outcome){ queue.push_back(7+accepted);++accepted;notified=false;}
     notice.sent(outcome);
   };
   auto consume=[&]{for(unsigned i=0;i<budget&&!queue.empty();++i)queue.pop_front();};
   ready();
   switch(pattern){
     case 0:send();consume();ready();break;
     case 1:consume();ready();send();ready();break;
     case 2:ready();send();ready();consume();ready();break;
     case 3:consume();send();consume();ready();send();ready();break;
     case 4:consume();ready();consume();ready();send();ready();break;
   }
   ready(); // stuck reader must not get another retry of same entry
   // Assert returned repeat value and effects as well as total callbacks.
   const int head=queue.empty()?-1:int(queue.front());
   const bool duplicate=notice.ready(head<0?nullptr:&slots[head],[&]{++observed;});
   row(r++,"fc-vt-notice",depth,budget,pattern,outcome,expected,0u,1u,observed,unsigned(duplicate),unsigned(attempts>=3));
 }
 return failures||r!=3011;
}
