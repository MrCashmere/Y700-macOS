// SPDX-License-Identifier: LicenseRef-MITNC-1.1
// Drives the staged FC parser and ledger with the same scripted firmware peer.
#define main original_stream_tests
#include "tests/stream_host.cpp"
#undef main
#include <cinttypes>
static void emptyRaw(Peer& peer,uint64_t token,unsigned index,uint32_t picture) {
  CHECK(peer.rawPending[index]);
  auto b=peer.raws[index];peer.rawPending[index]=false;
  b[7]=0;b[8]=uint32_t(token);b[9]=uint32_t(token>>32);b[10]=0;
  peer.reply({Peer::packet(Buffers,0,2,5,b),Peer::packet(0x03000162,0,2,1,{picture})});
}
static void row(unsigned r, unsigned depth,unsigned slot,unsigned variant,unsigned picture,bool expected,unsigned outputs,unsigned pending,unsigned requeued,bool ok) {
  std::printf("{\"round\":%u,\"name\":\"fc-avc-empty/depth=%u/raw=%u/token-class=%u/picture=%u\",\"expected\":{\"outputCount\":%u,\"rawRequeued\":%u,\"unretired\":%u},\"actual\":{\"outputCount\":%u,\"rawRequeued\":%u,\"unretired\":%u},\"status\":\"%s\"}\n",
    r,depth,slot,variant,picture,unsigned(expected),unsigned(!expected),depth+unsigned(variant==4),outputs,requeued,pending,ok?"PASS":"FAIL");
}
int main() {
  Fixture f;f.peer.n=9;const uint8_t au[]={0,0,0,1,0x41,0x9a,0x22};f.start(0x100000001ull);
  f.peer.output(0x100000001ull,2);f.pump();f.releaseAll();
  uint64_t retired=0x100000001ull;
  unsigned r=2511;
  for(unsigned depth=1;depth<=4;++depth)for(unsigned raw=0;raw<5;++raw)
  for(unsigned kind=0;kind<5;++kind)for(unsigned picture:{0u,2u}) {
    const unsigned before=failures;
    const uint64_t first=(uint64_t(r)<<32)|0xfffffff0u;
    for(unsigned i=0;i<depth;++i){CHECK(f.tx.streamSubmit(au,sizeof au,first+i)==0);f.pump();}
    uint64_t token=first;
    if(kind==1)token=first+17; // unknown token
    if(kind==2)token=retired;  // retired token from previous transaction
    if(kind==3) { // a completed token still owns another RAW; duplicate must not complete twice
      f.peer.output(first,2,0,5);f.pump();
      SelfTest<Peer>::OutputFrame held{};
      CHECK(f.tx.popOutput(held)&&held.token==first&&held.index==5);
    }
    if(kind==4) {token=first+21;CHECK(f.tx.ledger.accept(token,1,false));} // accepted, not submitted
    const unsigned decoded=f.tx.r.decoded;
    const unsigned ftbs=f.peer.ftbs;
    emptyRaw(f.peer,token,raw,picture);
    f.pump();
    const bool expect=kind==0;
    const unsigned outputs=f.tx.outputCount;
    const unsigned requeued=f.peer.ftbs-ftbs;
    const unsigned pending=f.tx.ledger.pending;
    CHECK(!f.tx.r.error&&f.tx.r.decoded==decoded+unsigned(expect));
    CHECK(outputs==unsigned(expect)&&requeued==unsigned(!expect));
    CHECK(pending==depth+unsigned(kind==4));
    CHECK(f.tx.ledger.rawHeld[raw]==expect&&f.peer.rawPending[raw]==!expect);
    if(expect){
      SelfTest<Peer>::OutputFrame out{};
      CHECK(f.tx.popOutput(out)&&out.token==token&&out.index==raw&&out.bytes==0);
      CHECK(f.tx.releaseOutput(out.index,out.token)==0);
    }
    if(kind==3)CHECK(f.tx.releaseOutput(5,first)==0);
    if(kind==4)CHECK(f.tx.ledger.retire(token));
    for(unsigned i=unsigned(kind==0||kind==3);i<depth;++i) {
      f.peer.output(first+i,2);f.pump();f.releaseAll();
    }
    CHECK(f.tx.ledger.pending==0&&f.tx.ledger.loansEmpty());
    retired=first+depth-1;
    row(r++,depth,raw,kind,picture,expect,outputs,pending,requeued,before==failures);
    if(failures)return 1; // stop rather than contaminate later scenarios
  }
  // Supplementary parser branch checks. We change only the codec metadata
  // for the exact empty-completion branch, preserving the script peer's AVC
  // RAW allocation. This is NOT HEVC, VP9 or AV1 decode/geometry evidence.
  for(auto codec:{caps::CodecId::Avc,caps::CodecId::Hevc,caps::CodecId::Vp9,caps::CodecId::Av1})
    for(bool noShow:{false,true}) {
      const auto token=(uint64_t(r++)<<32)|0xabc;
      CHECK(f.tx.streamSubmit(au,sizeof au,token,noShow)==0);f.pump();
      f.layout.general=true;f.layout.codec=codec;
      emptyRaw(f.peer,token,0,0);f.pump();
      f.layout.general=false;f.layout.codec=caps::CodecId::Avc;
      const bool completes=codec==caps::CodecId::Avc||codec==caps::CodecId::Hevc||noShow;
      CHECK(f.tx.outputCount==unsigned(completes));
      if(completes){
        SelfTest<Peer>::OutputFrame out{};
        CHECK(f.tx.popOutput(out)&&out.token==token&&out.bytes==0);
        CHECK(f.tx.releaseOutput(out.index,out.token)==0);
      } else {
        CHECK(f.tx.ledger.find(token)&&f.tx.ledger.find(token)->phase==stream::Phase::Submitted);
        f.peer.output(token,2);f.pump();f.releaseAll();
      }
      CHECK(f.tx.ledger.pending==0&&f.tx.ledger.loansEmpty());
      std::printf("CODEC %u NOSHOW %u completed=%u\n", unsigned(codec),unsigned(noShow),unsigned(completes));
    }
  f.drain();f.close();
  return r!=2719||failures;
}
