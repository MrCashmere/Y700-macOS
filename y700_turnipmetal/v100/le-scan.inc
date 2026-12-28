// SPDX-License-Identifier: LicenseRef-MITNC-1.0
static void testFcScanPolicy() {
  ErhaiBtHciShim shim;
  shim.resetController();
  shim.hasLeFeatures=true; // no optional PHY/DLE bits: test mandatory bit independently
  for(unsigned m=0;m<256;++m) {
    uint8_t mask[8]={uint8_t(m),0x80,0x55,0x77,0,0,0xfe,0xff};
    const uint8_t old[8]={uint8_t(m),0x80,0x55,0x77,0,0,0xfe,0xff};
    shim.sanitizeStandardCmd(0x2001u,mask,sizeof mask);
    assert(mask[0]==uint8_t(m | ((m&1u)?4u:0u)));
    for(unsigned j=1;j<8;++j) assert(mask[j]==old[j]);
  }
  // Original state machine and emitted standard scan command, not a copy
  // of the algorithm in the test. Vary field 3 independently from priority13.
  for(unsigned dup=0;dup<256;++dup) for(unsigned prio : {0u,1u,2u,255u}) {
    shim.resetController();
    uint8_t p[38]={};
    p[0]=4;p[1]=0x39;p[2]=2;p[3]=uint8_t(dup);p[9]=1;
    p[13]=uint8_t(prio);p[18]=1;p[21]=0x60;p[23]=0x30;
    assert(shim.tryStartSrsScanTranslation(p,sizeof p)&&shim.txReady);
    assert(shim.txBuf[1]==0x41 && shim.txBuf[2]==0x20);
    shim.consumeForwarded();
    shim.onScanTransComplete(1,0); // controller accepted 2041
    assert(shim.synthTxLen==10 && shim.synthTxBuf[1]==0x42 &&
           shim.synthTxBuf[4]==1 && shim.synthTxBuf[5]==(dup>2?1:dup));
  }
  std::puts("FC LE scan: 256 mask combinations and 1024 SRS filter/priority combinations PASS");
}
