// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "Y700Pan.h"
#include "PortEvents.h"

#include <atomic>
#include <cassert>
#include <cstdio>
#include <cstring>
#include <thread>

extern "C" int y700_dp_snapshot(Sm8750PortEvent *);
static void notify(uint8_t *b, uint8_t port, uint8_t pin, uint8_t marker=0) {
    const uint8_t header[] = {0x0c,0x80,0,0, 2,0,0,0, 0x16,0,1,0xff,port,1,2,0, 0,0,1,0xff,pin};
    memcpy(b,header,sizeof header);
    memset(b+sizeof header,marker,32-sizeof header);
}
static void response(UsbcPanState &s) {
    uint8_t reply[12] = {12,128,0,0,1,0,0,0,0x15};
    assert(s.in_flight);
    assert(usbc_pan_receive(&s,reply,sizeof reply)==UsbcPanIgnored && !s.in_flight);
}
static void ack() {
    uint8_t b[32]{};
    UsbcPanState s{1,0,0,0};
    assert(usbc_pan_next(&s,b)==24 && usbc_pan_read(b+12)==0x10);
    // During enable and ACK, including the same port as the request.
    const uint8_t ids[] = {0,0,1,1,0,1};
    for (unsigned i=0; i<sizeof ids; ++i) {
        notify(b,ids[i],0x43);
        assert(usbc_pan_receive(&s,b,32)==UsbcPanNotified);
        assert(!usbc_pan_next(&s,b));
        if (!i) {
            response(s);
            assert(usbc_pan_next(&s,b)==24 && usbc_pan_read(b+16)==ids[i]);
        }
    }
    for (unsigned i=1; i<sizeof ids; ++i) {
        response(s);
        const UsbcPanState saved=s;
        assert(usbc_pan_next(&s,b)==24);
        // A blocked transport must restore the FIFO and its cursor.
        s=saved;
        uint8_t retry[24];
        assert(usbc_pan_next(&s,retry)==24 && !memcmp(b,retry,24));
        assert(usbc_pan_read(b)==USBC_PAN_OWNER && usbc_pan_read(b+4)==1 &&
               usbc_pan_read(b+8)==0x15 && usbc_pan_read(b+12)==0x11 &&
               usbc_pan_read(b+16)==ids[i] && usbc_pan_read(b+20)==0);
    }
    response(s);
    assert(!usbc_pan_next(&s,b));
    notify(b,0,3);
    assert(usbc_pan_receive(&s,b,15)==UsbcPanIgnored);
    notify(b,3,3);
    assert(usbc_pan_receive(&s,b,32)==UsbcPanNotified && !s.pending);
    unsigned counts[3]{};
    for (unsigned i=0;i<4096;++i) {
        const auto id=uint8_t((i*i+i/7)%3);
        ++counts[id];
        notify(b,id,3);
        assert(usbc_pan_receive(&s,b,32)==UsbcPanNotified);
    }
    for (unsigned i=0;i<4096;++i) {
        assert(usbc_pan_next(&s,b)==24);
        const auto id=usbc_pan_read(b+16);
        assert(id<3 && counts[id]);
        --counts[id];
        response(s);
    }
    assert(!usbc_pan_next(&s,b) && !counts[0] && !counts[1] && !counts[2]);
}
static void readback(const Sm8750PortEvent &v) {
    assert(v.length==32 && !v.data[12] && v.data[20]==0x43);
    for (int i=21;i<32;++i) assert(v.data[i]==uint8_t(v.sequence));
}
static void snapshots() {
    sm8750_port_reset_for_test();
    uint8_t b[32];
    Sm8750PortEvent out{};
    assert(!y700_dp_snapshot(nullptr) && !y700_dp_snapshot(&out));
    notify(b,0,0x43,1);
    assert(!sm8750_port_publish(b,32)); // no clients yet
    notify(b,1,0,2);
    assert(!sm8750_port_publish(b,32));
    assert(y700_dp_snapshot(&out)==1 && out.sequence==1);
    readback(out);
    notify(b,0,0,3);
    assert(!sm8750_port_publish(b,32));
    assert(y700_dp_snapshot(&out)==1 && !out.data[20] && out.sequence==3);
    y700_pan_reset();
    assert(!y700_dp_snapshot(&out) && !out.length && sm8750_port_seen()==3);
    notify(b,0,0x43,4);
    assert(!sm8750_port_publish(b,32));
    assert(y700_dp_snapshot(&out)==1 && out.sequence==4);
    assert(!sm8750_port_publish(b,16) && !y700_dp_snapshot(&out));
    std::atomic_bool done{false};
    std::thread writer([&]{
        for (unsigned i=6;i<=50000;++i) {
            notify(b,0,0x43,uint8_t(i));
            sm8750_port_publish(b,32);
            if (!(i%127)) y700_pan_reset();
        }
        done.store(true);
    });
    do {
        if (y700_dp_snapshot(&out)) readback(out);
    } while (!done.load());
    writer.join();
    assert(y700_dp_snapshot(&out) && out.sequence==50000);
    readback(out);
}
int main() {
    ack();
    snapshots();
    puts("Y700 PAN: serialized ACK, transport rollback, overflow, DP replay and concurrent reset passed");
}
