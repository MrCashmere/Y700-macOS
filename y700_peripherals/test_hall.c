// SPDX-License-Identifier: BSD-2-Clause-Patent
// Full QMI ingress through the derived client, no vendor data or device.
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "HallClient.c"
static ScClient client;
static uint64_t ms;
static unsigned calls,key;
static int state,fail,allowed=1;
static unsigned msg;
int y700_lid_apply(int value) {
    ++calls;
    if(fail)return 0;
    state=value;
    return 1;
}
unsigned y700_power_epoch(void){return key;}
static uint64_t time_ms(void *p){(void)p;return ms;}
static int guard(void *p){(void)p;return allowed;}
static int send_q(void *p,const uint8_t *bytes,uint32_t n) {
    (void)p;
    SscQmi q;
    assert(!ssc_qmi_parse(bytes,n,&q));
    uint32_t len;
    const uint8_t *v=ssc_qmi_tlv(&q,0x01,&len);
    assert(len>27 && v && v[22]==0x15);
    msg=v[23]+256u*v[24];
    if(msg==SSC_MSG_SUID_REQ)assert(!memcmp(v+len-8,"hall",4));
    return 0;
}
static void ack(void) {
    unsigned txn=client.pending_txn;
    uint8_t ok[]={SSC_QMI_RESPONSE,txn&255,txn>>8,0x20,0,7,0,2,4,0,0,0,0,0};
    sc_receive(&client,ok,sizeof ok);
    assert(!client.pending);
}
static void report(SscSuid id,unsigned code,const uint8_t *data,unsigned len,uint64_t stamp) {
    uint8_t frame[256]={SSC_QMI_INDICATION,7,0,0x21,0,0,0,2};
    SpbOut o;
    spb_out(&o,frame+12,sizeof frame-12);
    uint32_t s=spb_open(&o,1);
    spb_put_fixed64(&o,1,id.low);
    spb_put_fixed64(&o,2,id.high);
    spb_close(&o,s);
    s=spb_open(&o,2);
    spb_put_fixed32(&o,1,code);
    spb_put_fixed64(&o,2,stamp);
    spb_put_bytes(&o,3,data,len);
    spb_close(&o,s);
    unsigned n=spb_done(&o);
    assert(n);
    frame[5]=5+n;
    frame[8]=2+n;
    frame[10]=n;
    sc_receive(&client,frame,12+n);
}
static void tick(unsigned dt){ms+=dt;sc_tick(&client);}
int main(void) {
    const ScOps ops={.now_ms=time_ms,.send=send_q,.may_request=guard};
    sc_init(&client,&ops);
    sc_service(&client,1,1);
    for(unsigned i=0;i<SC_TYPES;i++)client.sensor[i].lookup=SC_LOOKUP_ANSWERED;
    assert(sc_settled(&client));
    allowed=0;
    tick(0);
    assert(!client.pending);
    allowed=1;
    tick(0);
    assert(msg==SSC_MSG_SUID_REQ && client.pending && client.pending_type==-1);
    tick(2001);
    assert(client.timeouts==1 && !client.pending);
    tick(3000); ack();
    SscSuid id={3,7};
    const uint8_t lookup[]={10,4,'h','a','l','l',18,18,9,3,0,0,0,0,0,0,0,17,7,0,0,0,0,0,0,0};
    const uint8_t attr[]={10,15,8,16,18,11,10,9,33,1,0,0,0,0,0,0,0};
    report(ssc_suid_lookup,SSC_MSG_SUID_EVENT,lookup,sizeof lookup,1);
    tick(1); assert(msg==SSC_MSG_ATTR_REQ); ack();
    report(id,SSC_MSG_ATTR_EVENT,attr,sizeof attr,2);
    tick(1); assert(msg==SSC_MSG_ON_CHANGE_CONFIG); ack();
    assert(!client.malformed && sc_settled(&client));
    const uint8_t near[]={8,1,16,3},far[]={8,0,16,2};
    const uint8_t bad[][6]={{8,2,16,3},{8,0,16,0},{8,1,16,4},{8,1,8,0,16,3},{16,3},{8,1,16,128,128,128}};
    for(unsigned i=0;i<6;i++)report(id,770,bad[i],i<3?4:i==4?2:6,3);
    assert(client.malformed==6);
    report(id,770,near,4,4); tick(50);
    report(id,770,far,4,5); tick(110);
    assert(!state && !calls);
    report(id,770,near,4,6); tick(99); assert(!calls);
    fail=1;tick(1);assert(!state && calls==1);
    fail=0;tick(500);assert(state && calls==2);
    report(id,770,far,4,5);tick(120);assert(state && calls==2);
    report(id,770,far,4,7);tick(0);assert(!state && calls==3);
    report(id,770,near,4,8);tick(100);assert(state);
    ++key;tick(1);assert(!state);
    report(id,770,near,4,9);tick(250);assert(!state);
    report(id,770,far,4,10);tick(0);
    report(id,770,near,4,11);tick(110);assert(state);
    sc_service(&client,0,2);
    assert(!state && !client.pending && !sc_settled(&client));
    puts("PASS SSC QMI discovery / on-change / malformed and stale samples / debounce / power key / service loss");
}
