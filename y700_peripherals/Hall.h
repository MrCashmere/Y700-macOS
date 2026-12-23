/* SPDX-License-Identifier: BSD-2-Clause-Patent */
/* Included in the board's derived SensorsClient.c only. One physical SSC,
 * one client thread. Keep the six-slot ScClient ABI used by the stream engine. */
extern int y700_lid_apply(int);
extern unsigned y700_power_epoch(void);
enum { FIND_HALL, ATTR_HALL, ARM_HALL, LIVE_HALL, IDLE_HALL };
static struct HallState {
    SscSuid id;
    unsigned step, tries, key;
    uint64_t next, stamp, due;
    int desired, applied, override;
} hall;

static int hall_value(const SscEvent *ev) {
    SpbIn in;
    uint32_t field,wire;
    uint64_t state=0,quality=0;
    unsigned mask=0;
    spb_in(&in,ev->payload,ev->length);
    int rc;
    while((rc=spb_next(&in,&field,&wire))==1){
        if(field==1 || field==2){
            if((mask&field) || spb_varint_value(&in,wire,field==1?&state:&quality))return -1;
            mask|=field;
        }else if(spb_skip(&in,wire))return -1;
    }
    return !rc && mask==3 && state<2 && quality>=1 && quality<=3 ? (int)state:-1;
}
static void hall_reset(void) {
    int held=hall.applied && !y700_lid_apply(0);
    hall=(struct HallState){.applied=held};
}
static void hall_step(unsigned step) {
    hall.step=step;
    hall.tries=0;
    hall.next=0;
}
static int hall_lookup(const SscSuidEvent *se) {
    const char *s=se->data_type;
    if(!(s[0]=='h' && s[1]=='a' && s[2]=='l' && s[3]=='l' && !s[4]))return 0;
    if(!se->count || (!se->suid[0].low && !se->suid[0].high)){
        hall_reset();
        hall_step(IDLE_HALL); /* subscribed lookup will report late arrivals */
    }else if(!ssc_suid_equal(&hall.id,&se->suid[0])){
        hall_reset();
        hall.id=se->suid[0];
        hall_step(ATTR_HALL);
    }
    return 1;
}
static int hall_event(ScClient *c,const SscSuid *id,const SscEvent *ev) {
    if(!(hall.id.low || hall.id.high) || !ssc_suid_equal(&hall.id,id))return 0;
    if(ev->msg_id==SSC_MSG_ERROR_EVENT){
        hall_reset();
        hall_step(IDLE_HALL);
    }else if(ev->msg_id==SSC_MSG_ATTR_EVENT){
        SscAttrs a;
        ssc_attrs_clear(&a);
        if(ssc_parse_attr_event(ev->payload,ev->length,&a)){ c->malformed++; return 1; }
        if(a.available==0 || a.stream_type!=SSC_STREAM_ON_CHANGE){
            hall.desired=0;
            hall_step(IDLE_HALL);
        }else if(hall.step!=LIVE_HALL)hall_step(ARM_HALL);
    }else if(ev->msg_id==770 && (hall.step==LIVE_HALL || (hall.step==ARM_HALL && hall.tries))){
        int value=hall_value(ev);
        if(value<0){c->malformed++;return 1;}
        if(ev->timestamp<=hall.stamp)return 1;
        hall.stamp=ev->timestamp;
        hall_step(LIVE_HALL);
        if(!value)hall.override=0;
        if(hall.override)return 1;
        if(hall.desired!=value){
            hall.desired=value;
            hall.key=y700_power_epoch();
            hall.due=now(c)+(value?100:0);
        }
    }
    return 1;
}
static void hall_tick(uint64_t t) {
    if(hall.desired && hall.key!=y700_power_epoch()){
        hall.desired=0;
        hall.override=1;
        hall.due=0;
    }
    if(hall.applied==hall.desired || t<hall.due)return;
    if(y700_lid_apply(hall.desired))hall.applied=hall.desired;
    else hall.due=t+500;
}

static void hall_next(ScClient *c,uint64_t t) {
    if(hall.step>=LIVE_HALL || hall.tries>=SC_ATTR_TRIES || t<hall.next)return;
    if(c->ops->may_request && !c->ops->may_request(c->ops->context))return;
    uint8_t payload[64],msg[160],qmi[200];
    int lookup=hall.step==FIND_HALL;
    uint32_t n=lookup?ssc_build_suid_req(payload,sizeof payload,"hall",1,1):0;
    uint32_t id=lookup?SSC_MSG_SUID_REQ:hall.step==ATTR_HALL?SSC_MSG_ATTR_REQ:SSC_MSG_ON_CHANGE_CONFIG;
    uint32_t m=ssc_build_request(msg,sizeof msg,lookup?&ssc_suid_lookup:&hall.id,id,
                                  SSC_DELIVERY_WAKEUP,n?payload:0,n,-1);
    uint16_t txn=c->next_txn;
    c->next_txn=txn==0xffff?1:txn+1;
    uint32_t q=m?ssc_build_qmi_request(qmi,sizeof qmi,txn,msg,m,-1):0;
    hall.tries++;
    hall.next=t+SC_ATTR_MS;
    if(!q || (lookup && !n) || c->ops->send(c->ops->context,qmi,q)){
        c->refused++;
        if(c->ops->result)c->ops->result(c->ops->context,0);
        return;
    }
    c->pending=1;
    c->pending_type=-1;
    c->pending_lookup=lookup;
    c->pending_txn=txn;
    c->sent_ms=t;
    c->requests++;
}
