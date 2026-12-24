// SPDX-License-Identifier: GPL-2.0-only
static erhaidpext::Timing mode(Rig &f,unsigned hz) {
    const auto *menu=f.dock.catalog();
    assert(menu);
    for (unsigned i=0;i<menu->count;i++) if (menu->items[i].refreshHz==hz) return menu->items[i];
    return {};
}
static void checkStream(Rig &f) {
    auto &r=f.display.link;
    assert(f.dock.displaying() && mode(f,240).id==f.dock.catalog()->activeId);
    assert(lab.fec && lab.decoder && lab.dto==0x30109 && lab.count==426);
    assert(lab.flushes==1 && lab.ppsWrites==22);
    assert(qhd8::linkOk(f.display.trainedLink()) && (r[0]&0x03c01000)==0x03c01000);
    assert(r[0x10/4]==0x99b5 && r[0x18/4]==0x8000 && r[0x1c/4]==(1490u<<16|2720));
    assert(r[0x4c/4]==46 && r[0x30/4]==(23u<<16|29));
    assert(r[0x180/4]==0x02800871 && r[0x184/4]==0x007f1000 && r[0x188/4]==0xa22300);
    constexpr unsigned expected[]={
        0xcc7cbfdf,0xa3372e63,0x99db589f,0xe24427c4,0x74408aad,0x0000b500,0,
        0x89000012,0xa0058030,0x1000000a,0x80028002,0x41020002,0xa5012000,
        0x0c000800,0x4f056706,0xe0100018,0x00200c03,0x330b0b06,0x382a1c0e,
        0x69625446,0x7b797770,0x02017e7d,0x40090001,0xfc19be09,0xf819fa19,
        0x781a381a,0xb62ab61a,0xf42af42a,0x7463344b
    };
    static_assert(sizeof(expected)==0x200-0x18c);
    for (unsigned i=0;i<29;i++) assert(r[0x18c/4+i]==expected[i]);
    verifyDpu(true);
}
static void together() {
    for (unsigned pin:{4u,6u}) for (unsigned cc:{1u,2u}) for (bool videoFirst:{false,true}) {
        Rig f(pin,cc);
        f.open();
        const auto writes=f.b.sharedWrites;
        if (!videoFirst) f.connect();
        assert(f.dock.display() && !lab.writes);
        auto rgb=mode(f,120),t=mode(f,240);
        assert(t.id && rgb.id && f.dock.catalog()->activeId==mode(f,60).id);
        f.sound();
        auto bad=t; bad.hfp++;
        assert(!f.dock.display(bad) && f.dock.audioPhase()==Phase::playing && !lab.writes);
        assert(!f.dock.display(t) && f.display.linkUp());
        f.drain();
        assert(f.dock.display(t));
        checkStream(f);
        f.sound();
        if (videoFirst) f.connect();
        assert(f.poll()==Progress::gen2);
        auto irq=report(2,pin,cc);
        irq.data[20]|=128;
        assert(f.dock.notice(1,irq) && f.dock.display());
        const auto gen=f.dock.videoGeneration();
        const auto pcm=f.b.pcm;
        for (unsigned i=0;i<8;i++) {
            f.b.selected=2; ++f.b.dataId;
            assert(f.poll()==Progress::drain);
            f.usbOff();
            assert(f.next()); f.ack();
            assert(f.start()==Progress::idle && f.dock.audioPhase()==Phase::playing);
            f.b.selected=1; ++f.b.dataId;
            assert(f.start()==Progress::idle);
            ++f.status.seq; ++f.status.generation;
            f.connect();
            assert(f.poll()==Progress::gen2 && f.next()); f.ack();
            assert(f.display.starts==2 && f.display.stops==1 && f.dock.videoGeneration()==gen);
            assert(f.b.sharedWrites==writes && (f.display.link[0x200/4]&1));
            checkStream(f);
        }
        assert(f.b.pcm==pcm+16);
        assert(!f.dock.display(rgb));
        f.drain();
        assert(f.dock.display(rgb) && f.dock.catalog()->activeId==rgb.id);
        assert(!lab.decoder && !lab.fec && !lab.dto && !lab.count && !f.display.link[0x180/4]);
        verifyDpu(false);
        f.sound();
        assert(f.poll()==Progress::gen2);
        f.close();
    }
    puts("DSC8 2560x1440@240 + stereo PCM + Gen2, D/F x CC1/2 x 2 orders, IRQ, 64 USB handoffs and RGB120 return passed");
}
static void admission() {
    for (unsigned test=0;test<14;test++) {
        Rig f;
        switch (test) {
            case 0: lab.caps[0]=2; break; // pass-through only
            case 1: lab.caps[1]=0x11; break;
            case 2: lab.caps[4]=0; break;
            case 3: lab.caps[5]=8; break;
            case 4: lab.caps[6]=0; break;
            case 5: lab.caps[9]=0; break;
            case 6: lab.caps[10]=0; break;
            case 7: lab.caps[11]=15; break;
            case 8: lab.caps[12]=7; break;
            case 9: lab.supportsFec=0; break;
            case 10: lab.grant=false; break;
            case 11: lab.advertise=false; break;
            case 12: f.display.audio=false; break;
            case 13: lab.stale=true; break;
        }
        f.open();
        assert(f.dock.display() && !mode(f,240).id && mode(f,120).id);
        assert(!lab.writes && !lab.dceWrites && (test<10 || !lab.reads));
        f.close();
    }
    for (unsigned pin:{3u,5u}) for (unsigned cc:{1u,2u}) {
        Rig f(pin,cc);
        f.open();
        assert(f.dock.display());
        auto t=mode(f,240);
        assert(t.id && f.dock.display(t) && f.dock.catalog()->activeId==t.id);
        assert(!lab.reads && !lab.writes && !lab.dceWrites && f.display.trainedLink().lanes==4);
        f.sound(); f.close();
    }
    puts("14 capability/ownership exclusions, C/E x CC1/2 uncompressed RGB240 and audio passed");
}
static void rollback() {
    for (unsigned test=0;test<32;test++) {
        Rig f;
        f.open(); f.connect();
        assert(f.dock.display());
        auto t=mode(f,240);
        if (test%2) assert(f.dock.display(mode(f,120)));
        auto baseline=f.dock.catalog()->activeId;
        assert(mode(f,test%2?120:60).id==baseline);
        f.sound();
        assert(!f.dock.display(t));
        f.drain();
        for (unsigned i=0x184;i<0x200;i+=4) f.display.link[i/4]=0xcafe0000|i;
        switch(test) {
            case 0: lab.timeout=true; break; // stale 0x280=1 must not count
            case 1: lab.lateNack=true; break;
            case 2: reservePanel(); break;
            case 3: lab.failDce=0x82134; break;
            case 4: lab.failDce=0x82f84; break;
            case 5: lab.failWord=0x180; break;
            case 6: lab.failWord=0x107c; break;
            case 7: lab.failWord=0x1084; break;
            case 8: lab.caps[4]=0; break;
            case 9: lab.supportsFec=0; break;
            default: lab.failWord=0x1a8+4*(test-10); break;
        }
        assert(f.dock.display(t) && f.dock.catalog()->activeId==baseline);
        assert(!lab.decoder && !lab.fec && !lab.dto && !lab.count && !f.display.link[0x180/4]);
        assert(!lab.failDce && !lab.failWord && (!lab.busy || !lab.dceWrites));
        for (unsigned i=0x184;i<0x200;i+=4) assert(f.display.link[i/4]==(0xcafe0000|i));
        verifyDpu(false);
        f.sound();
        assert(f.poll()==Progress::gen2);
        f.close();
    }
    puts("32 fallback cases including every PPS word, stale FEC, late AUX failure, both encoders and panel conflict passed");
}
static void release() {
    for (unsigned fault:{0u,1u,2u,3u,4u,5u,6u}) {
        Rig f;
        f.open(); f.connect();
        assert(f.dock.display());
        auto t=mode(f,240);
        assert(f.dock.display(t));
        checkStream(f);
        f.sound();
        if (!fault) lab.blockSource=true;
        if (fault==1) blockStop(true);
        if (fault==2) lab.failUndo=true;
        if (fault==3) assert(f.dock.notice(1,report(2,4,1,false)));
        if (fault>=4) {
            auto irq=report(2,4,1); irq.data[20]|=128;
            if (fault==4) lab.decoder=0;
            if (fault==5) lab.status|=2;
            if (fault==6) f.display.link[0x180/4]=0;
            assert(f.dock.notice(1,irq));
        }
        auto writes=lab.writes;
        assert(!f.dock.display({},fault<3));
        f.drain();
        if (fault<3) {
            assert(!f.dock.display() && f.display.stopPending() && auxMode[0]);
            assert(f.poll()==Progress::gen2 && !f.dock.catalog() && !f.audio());
            blockStop(false); lab.failUndo=lab.blockSource=false;
        }
        if (fault==3) {
            assert(!f.dock.display() && lab.writes==writes && !auxMode[0]);
        } else {
            assert(f.dock.display() && mode(f,60).id==f.dock.catalog()->activeId);
            assert(!lab.fec && !lab.decoder);
        }
        assert(!lab.dto && !lab.count && f.poll()==Progress::gen2);
        verifyDpu(false);
        f.close();
    }
    puts("PPS/INTF0/AUX undo retry, HPD loss and IRQ decoder/FEC/packetizer loss passed");
}
static void downgrade() {
    Rig f;
    f.open(); f.connect();
    assert(f.dock.display());
    auto t=mode(f,240);
    assert(f.dock.display(mode(f,120)));
    lab.lowerRate=true; // HBR3 loses clock recovery, HBR2 still trains
    assert(f.dock.display(t));
    assert(f.display.trainedLink().rateKhz==sm8750dp::kDpHbr2Khz);
    assert(!mode(f,240).id && !mode(f,120).id && mode(f,60).id==f.dock.catalog()->activeId);
    assert(lab.writes && !lab.fec && !lab.decoder && !lab.ppsWrites && !lab.dceWrites);
    f.sound(); assert(f.poll()==Progress::gen2);
    f.close();
    puts("HBR3 training loss with FEC armed, HBR2 RGB fallback + PCM + Gen2 passed");
}
static void busySink() {
    for (bool otherDecoder:{false,true}) {
        Rig f;
        f.open(); f.connect();
        assert(f.dock.display());
        auto t=mode(f,240);
        if (otherDecoder) lab.decoder=1;
        else lab.fec=0x02;
        assert(f.dock.display(t) && mode(f,60).id==f.dock.catalog()->activeId);
        assert(!lab.writes && !lab.dceWrites && lab.decoder==otherDecoder &&
               lab.fec==(otherDecoder?0:2) && f.poll()==Progress::gen2);
        f.close();
        assert(!lab.writes);
    }
    puts("Existing receiver DSC or FEC counter ownership preserved");
}
int main() {
    setbuf(stdout,nullptr);
    together(); admission(); rollback(); release(); downgrade(); busySink();
    return 0;
}
