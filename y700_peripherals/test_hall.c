// SPDX-License-Identifier: LicenseRef-MITNC-1.0
// Full QMI ingress through the derived client, no vendor data or device.
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "HallClient.c"
static ScClient client;
static uint64_t ms;
static unsigned calls,key;
static int state,fail,allowed=1,blocked;
static unsigned msg,failed,passed,stages;
static void outcome(void *p,int ok){(void)p;if(ok)++passed;else ++failed;}
static void record(void *p,const char *line){
    (void)p;
    if(strstr(line,"Y700 Hall: lookup"))stages|=1;
    if(strstr(line,"Y700 Hall: attributes"))stages|=2;
    if(strstr(line,"Y700 Hall: subscribe"))stages|=4;
    if(strstr(line,"Y700 Hall: first event"))stages|=8;
    if(strstr(line,"Y700 Hall: power key override"))stages|=16;
    if(strstr(line,"retry_ms"))stages|=32;
}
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
    return blocked;
}
static void response(unsigned rejected) {
    assert(client.pending);
    unsigned txn=client.pending_txn;
    uint8_t ok[]={SSC_QMI_RESPONSE,txn&255,txn>>8,0x20,0,7,0,2,4,0,rejected,0,rejected,0};
    sc_receive(&client,ok,sizeof ok);
    assert(!client.pending);
}
static void ack(void){response(0);}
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
static void announce(const char *type,SscSuid sensor){
    uint8_t payload[64];
    SpbOut o;
    spb_out(&o,payload,sizeof payload);
    spb_put_string(&o,1,type);
    unsigned mark=spb_open(&o,2);
    spb_put_fixed64(&o,1,sensor.low);
    spb_put_fixed64(&o,2,sensor.high);
    spb_close(&o,mark);
    report(ssc_suid_lookup,SSC_MSG_SUID_EVENT,payload,spb_done(&o),1);
}
static void tick(unsigned dt){ms+=dt;sc_tick(&client);}
static void settle(void){
    for(unsigned i=0;i<SC_TYPES;i++)client.sensor[i].lookup=SC_LOOKUP_ANSWERED;
    assert(sc_settled(&client));
}
static void advance(void){
    assert(hall.next>=ms && hall.next-ms<=60000);
    tick((unsigned)(hall.next-ms));
}
static const SscSuid id={3,7};
static const uint8_t lookup[]={10,4,'h','a','l','l',18,18,9,3,0,0,0,0,0,0,0,17,7,0,0,0,0,0,0,0};
static const uint8_t attr[]={10,15,8,16,18,11,10,9,33,1,0,0,0,0,0,0,0};
static void discover(void){
    if(!client.pending)advance();
    assert(msg==SSC_MSG_SUID_REQ);ack();
    report(ssc_suid_lookup,SSC_MSG_SUID_EVENT,lookup,sizeof lookup,1);
    tick(1);assert(msg==SSC_MSG_ATTR_REQ);ack();
}
static void arm(void){
    report(id,SSC_MSG_ATTR_EVENT,attr,sizeof attr,2);
    tick(1);assert(msg==SSC_MSG_ON_CHANGE_CONFIG);ack();
}
int main(void) {
    const ScOps ops={.now_ms=time_ms,.send=send_q,.may_request=guard,.result=outcome,.trace=record};
    sc_init(&client,&ops);
    sc_service(&client,1,1);
    settle();
    allowed=0;
    tick(0);
    assert(!client.pending);
    allowed=1;
    tick(0);
    assert(msg==SSC_MSG_SUID_REQ && client.pending && client.pending_type==-1);
    tick(2001);
    assert(client.timeouts==1 && !client.pending);
    tick(3000); ack();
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
    sc_service(&client,1,3);settle();
    // A real accelerometer attribute request wins before any optional Hall work.
    ScSensor *a=&client.sensor[SC_ACCEL];
    a->found=1;a->attr=SC_ATTR_TODO;a->suid=(SscSuid){5,9};
    tick(1);assert(client.pending_type==SC_ACCEL && msg==SSC_MSG_ATTR_REQ);ack();
    tick(1);assert(!client.pending);
    report(a->suid,SSC_MSG_ATTR_EVENT,attr,sizeof attr,3);
    assert(a->attr==SC_ATTR_READ && sc_settled(&client));
    ScSensor snapshot=*a;
    // Local queue failure, then remote rejection and a response timeout.
    unsigned prev=failed;
    blocked=1;tick(1);assert(!client.pending);blocked=0;
    advance();response(1);
    advance();tick(SC_RESPONSE_MS);
    assert(!client.pending && hall.next>ms && failed==prev+3);
    discover();
    // Two more accepted attribute requests without an event. Rediscover.
    advance();ack();advance();ack();advance();
    assert(!client.pending && hall.step==FIND_HALL && hall.next>ms);
    discover();
    // Rejected subscriptions must not turn a stray sample into screen-off.
    report(id,SSC_MSG_ATTR_EVENT,attr,sizeof attr,4);
    tick(1);response(1);
    report(id,770,near,4,5);tick(110);assert(!state);
    advance();ack();advance();ack();advance();
    assert(hall.step==ARM_HALL && !client.pending);
    report(id,770,near,4,6);tick(110);assert(state);
    // An absent stream type while live must release the panel and restart.
    const uint8_t missing[]={8,1},err[]={8,2};
    report(id,SSC_MSG_ATTR_EVENT,missing,sizeof missing,7);
    assert(!state && hall.step==FIND_HALL);
    discover();arm();report(id,770,near,4,8);tick(110);assert(state);
    ++key;tick(1);assert(!state);
    report(id,SSC_MSG_ERROR_EVENT,err,sizeof err,9);
    assert(client.errors==1 && hall.step==FIND_HALL);
    discover();arm();
    report(id,770,near,4,10);tick(110);assert(!state);
    report(id,770,far,4,11);report(id,770,near,4,12);tick(110);assert(state);
    assert(!memcmp(&snapshot,a,sizeof snapshot) && sc_settled(&client));
    fail=1;sc_service(&client,0,4);assert(state);
    fail=0;tick(499);assert(state);tick(1);assert(!state);
    sc_service(&client,1,5);settle();
    tick(1);ack();
    report(ssc_suid_lookup,SSC_MSG_SUID_EVENT,lookup,6,1);
    assert(hall.step==FIND_HALL && hall.next>ms);
    discover();arm();report(id,770,near,4,1);tick(110);assert(state);
    ++key;sc_service(&client,1,6);assert(!state);
    settle();tick(1);discover();arm();report(id,770,near,4,1);tick(110);assert(!state);
    report(id,770,far,4,2);report(id,770,near,4,3);tick(110);assert(state);
    assert(stages==63 && passed>0 && !client.pending);
    // The stream consumes the first float as lux. An unsolicited RGB
    // announcement (colour temperature first) must never take that slot.
    const SscSuid als={11,12},rgb={13,14};
    ScSensor *light=&client.sensor[SC_LIGHT];
    unsigned unexpected=client.unexpected;
    announce("rgb",rgb);
    assert(!light->found && client.unexpected==unexpected+1);
    announce("ambient_light",als);
    assert(light->found && ssc_suid_equal(&light->suid,&als));
    report(als,SSC_MSG_ATTR_EVENT,attr,sizeof attr,2);
    announce("rgb",rgb);
    assert(light->attr==SC_ATTR_READ && ssc_suid_equal(&light->suid,&als));
    assert(client.unexpected==unexpected+2 && ssc_suid_equal(&hall.id,&id));
    puts("PASS ambient_light discovery isolated from RGB and Hall");
    printf("PASS Hall QMI discovery, retries, late events, power override, service recovery, accelerometer isolation (%u ACK, %u failures)\n",passed,failed);
}
