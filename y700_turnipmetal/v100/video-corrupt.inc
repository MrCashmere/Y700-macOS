// SPDX-License-Identifier: LicenseRef-MITNC-1.0
static void testFcPictureRecovery() {
  const uint8_t au[]={0,0,0,1,0x41,0x9a,0x22};
  for(uint32_t info:{0x06000002u,0x06000004u}) {
    Fixture f;f.start(91);f.peer.output(91,2);f.pump();f.releaseAll();
    SelfTest<Peer>::OutputFrame out;
    CHECK(f.tx.streamSubmit(au,sizeof au,92)==0&&f.tx.streamSubmit(au,sizeof au,93)==0);f.pump();
    f.peer.output(92,2,0,64,false,info);f.pump();
    CHECK(f.tx.popOutput(out)&&out.token==92&&out.index!=~0u&&out.bytes==0);
    CHECK(f.tx.releaseOutput(out.index,out.token)==0);
    f.peer.output(93,2);f.pump();
    CHECK(f.tx.popOutput(out)&&out.token==93&&out.bytes==kRawBytes);
    CHECK(f.tx.releaseOutput(out.index,out.token)==0);
    CHECK(!f.tx.r.error&&f.tx.ledger.pending==0);f.drain();f.close();
    // A corrupt picture still requires a real accepted token and RAW owner.
    Fixture bad;bad.start(94);bad.peer.output(999,2,0,64,false,info);
    CHECK(bad.tx.pump()!=0&&bad.tx.r.error);bad.tx.shutdown();
    Fixture ro;ro.start(95);ro.peer.output(95,2,0x10,64,false,info);
    CHECK(ro.tx.pump()!=0&&ro.tx.r.error);ro.tx.shutdown();
  }
  // The firmware's fatal warning is not a recoverable single-picture flag.
  Fixture fatal;fatal.start(96);fatal.peer.output(96,2,0,64,false,0x06000001);
  CHECK(fatal.tx.pump()!=0&&fatal.tx.r.error);fatal.tx.shutdown();
  // A recoverable error delivered by a peer's pump has already been saved.
  // Retiring that owner must proceed through actual STOP/CLOSE, not consume the
  // stale routed error a second time. Fatal core states remain rejected.
  Fixture routed;routed.start(97);routed.tx.fail(kErrHfi,0x04000001);
  routed.tx.routedError=kErrHfi;
  CHECK(routed.tx.sessionRecoverable());
  CHECK(routed.tx.shutdown(true,true)==0&&routed.tx.r.closed&&routed.peer.closes==1);
  std::puts("FC decoder: corrupt/overflow null frames, valid next frames, invalid token/readonly/fatal rejection, routed cleanup PASS");
}
