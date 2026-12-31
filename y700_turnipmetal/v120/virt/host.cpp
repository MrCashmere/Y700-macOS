// SPDX-License-Identifier: LicenseRef-MITNC-1.1
#include "FcGuest.h"
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
extern "C" bool fc_adt_update_rm(const void*,size_t,unsigned char*,size_t*,size_t);
using namespace gunyah;
using namespace fcvirt;
static_assert(sizeof(Sm8750GunyahEvent)==32 && sizeof(RpcHeader)==8);
constexpr uint64_t GiB=1ull<<30;
#define CHECK(X) do { if (!(X)) { std::fprintf(stderr,"FAIL line %d: %s\n",__LINE__,#X); return 1; } } while(0)
#define PASS(NAME) std::puts("PASS " NAME)
static std::vector<uint8_t> load(const char* p) {
    std::ifstream in(p,std::ios::binary); if (!in) std::exit(3);
    return std::vector<uint8_t>(std::istreambuf_iterator<char>(in),{});
}
int main(int argc,char**argv) {
   if(argc==6 && std::string(argv[1])=="handoff") {
       auto f=load(argv[2]),a=load(argv[3]); size_t n=a.size(),room=n+std::stoul(argv[5]); a.resize(room); const auto before=a;
       if(!fc_adt_update_rm(f.data(),f.size(),a.data(),&n,room)) return a==before && n==before.size()-std::stoul(argv[5]) ? 2 : 4;
       std::ofstream out(argv[4],std::ios::binary);out.write(reinterpret_cast<const char*>(a.data()),n);return out?0:3;
   }
   if(argc==3 && std::string(argv[1])=="decode") {
       const auto b=load(argv[2]); Queues q{}; if(!q.decode(b.data(),b.size())) return 2;
       std::printf("%llu %llu %u %u\n",(unsigned long long)q.tx,(unsigned long long)q.rx,q.txIntid,q.rxIntid);return 0;
   }
   if (argc!=1) return 3;
   Ledger b{}; uint64_t ramA=0,bootA=0,ramB=0,none=0;
   CHECK(approvedFcBudget==0 && !b.charge(approvedFcBudget,unit,none)); PASS("runtime-off");
   CHECK(!limit(12*GiB,4*GiB,0)); PASS("no-accepted-cap-no-guest");
   CHECK(limit(12*GiB,4*GiB,10*GiB)==(6656ull<<20)); PASS("host-floor-plus-1536MiB");
   CHECK(limit(16*GiB,4*GiB,3*GiB+unit-1)==3*GiB); PASS("approved-ceiling-rounded-down");
   CHECK(!limit(100,0,GiB)&&!limit(vram,GiB,GiB)); PASS("no-headroom");
   CHECK(!b.charge(8*unit,0,ramA)&&!b.charge(8*unit,unit-1,ramA)&&b.active==0); PASS("nonempty-aligned-parcels");
   CHECK(b.charge(8*unit,4*unit,ramA)&&b.charge(8*unit,unit,bootA)&&b.charge(8*unit,3*unit,ramB));
   CHECK(!b.charge(8*unit,unit,none)&&b.active==8*unit); PASS("image-and-second-VM-count-together");
   CHECK(!b.charge(9*unit,unit,ramA)&&b.active==8*unit); PASS("duplicate-ticket-refused");
   CHECK(b.finish(bootA,true)&&b.active==7*unit&&!b.finish(bootA,true)); PASS("confirmed-release-once");
   CHECK(b.finish(ramA,false)&&b.active==3*unit&&b.quarantined==4*unit&&!b.charge(8*unit,2*unit,none)); PASS("unconfirmed-reclaim-quarantined");
   CHECK(b.finish(ramB,true)&&b.charge(8*unit,4*unit,ramB)&&!b.charge(8*unit,unit,none)); PASS("other-owner-release-does-not-free-quarantine");
   CHECK(!b.charge(UINT64_MAX,UINT64_MAX-unit+1,none)&&b.quarantined==4*unit); PASS("no-wrap-in-budget");
   // Mirroring the staged driver's state-lock serialization; only two parcels fit until join/release.
   Ledger group{}; std::array<uint64_t,8> t{}; std::mutex m; std::vector<std::thread> threads;
   for (size_t i=0;i<t.size();++i) threads.emplace_back([&,i]{ std::lock_guard<std::mutex> g(m);group.charge(2*unit,unit,t[i]);});
   for(auto &th:threads) th.join();
   unsigned owners=0;for(auto &ticket:t) if(ticket){++owners;CHECK(group.finish(ticket,true));}
   CHECK(owners==2&&group.active==0&&group.quarantined==0); PASS("concurrent-admission-through-lock");
   Sm8750GunyahEvent e{};for(uint64_t w:{1u,2u,4u,8u}){CHECK(mapIo(kMmioRead,0x1000,w,0xdead,e)&&e.event==kSm8750GunyahEventRead&&e.value==0&&e.width==w);}
   PASS("valid-read-widths-zero-value");
   for(uint64_t w:{1u,2u,4u,8u}){CHECK(mapIo(kMmioWrite,0x2000,w,0x8877665544332211ull,e)&&e.event==kSm8750GunyahEventWrite&&e.address==0x2000&&e.value==0x8877665544332211ull);}
   PASS("valid-write-widths-preserve-value");
   CHECK(!mapIo(kReady,0,1,0,e)&&!mapIo(kMmioRead,0,3,0,e)&&!mapIo(kMmioWrite,UINT64_MAX,2,0,e)); PASS("unsupported-io-shape-rejected");
   // One complete notification received while a legitimate, fragmented reply was pending.
   Assembler a{};RpcHeader h{kRpcApi,uint8_t(kTypeReply|1<<2),77,kMemLend}, note{kRpcApi,kTypeNotification,0,kNotifyVmExited};
   CHECK(a.feed(reinterpret_cast<uint8_t*>(&h),sizeof h)==Assembler::Event::none);
   CHECK(a.feed(reinterpret_cast<uint8_t*>(&note),sizeof note)==Assembler::Event::complete&&a.droppedReplyTo(kMemLend,77)&&!a.droppedReplyTo(kMemLend,78));
   PASS("interleaved-rm-notification-matches-owner");
   uint8_t wire[128]{};const uint16_t host=3;const MemEntry range{0x200000,unit};
   const size_t lend=encodeMemory(wire,0,45,7,nullptr,&range,1,false);
   CHECK(lend==40&&wire[8]==1&&wire[12]==45);const size_t share=encodeMemory(wire,SM8750_GUNYAH_RAM_LABEL,45,7,&host,&range,1,false);
   CHECK(share==44&&wire[8]==2&&wire[12]==45&&wire[16]==host); PASS("image-lend-vs-shared-guest-ram");
}
