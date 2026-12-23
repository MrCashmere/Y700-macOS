/* SPDX-License-Identifier: LicenseRef-MITNC-1.0 */
/* Included in the board's derived SensorsClient.c only. One physical SSC,
 * one client thread. Keep the six-slot ScClient ABI used by the stream engine. */
extern int y700_lid_apply(int);
extern unsigned y700_power_epoch(void);
enum { FIND_HALL, ATTR_HALL, ARM_HALL, LIVE_HALL };
static struct HallState {
    SscSuid id;
    unsigned step, tries, key, request_step, backoff;
    int sent, subscribed, apply_error;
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
static void hall_step(unsigned step) {
    hall.step=step;
    hall.tries=hall.sent=0;
    hall.next=0;
}

/* Always release a masked panel after transport loss. A failed apply
 * remains pending even while the service is down. Preserve the manual
 * override through discovery until a newer reliable FAR event arrives. */
static void hall_tick(ScClient *c,uint64_t t) {
    if((hall.desired || hall.applied) && hall.key!=y700_power_epoch()){
        hall.key=y700_power_epoch();
        hall.desired=0;
        hall.override=1;
        hall.due=0;
        trace(c,"Y700 Hall: power key override",-1,0,0);
    }
    if(hall.applied==hall.desired || t<hall.due)return;
    if(y700_lid_apply(hall.desired)){
        hall.applied=hall.desired;
        hall.apply_error=0;
    }else{
        if(!hall.apply_error)trace(c,"Y700 Hall: panel retry",-1,"close",hall.desired);
        hall.apply_error=1;
        hall.due=t+500;
    }
}

static void hall_open(ScClient *c) {
    if(hall.desired){
        if(hall.key!=y700_power_epoch())hall.override=1;
        hall.desired=0;
        hall.due=0;
    }
    if(hall.applied)hall_tick(c,now(c));
}
static void hall_reset(ScClient *c) {
    if(hall.step!=FIND_HALL || hall.tries || hall.next)
        trace(c,"Y700 Hall: service reset",-1,"generation",c->generation);
    hall_open(c);
    hall_step(FIND_HALL);
    hall.id=(SscSuid){0};
    hall.stamp=0;
    hall.backoff=0;
    hall.subscribed=0;
    hall.key=y700_power_epoch();
}

/* Never leave the sensor permanently disabled after the third missed
 * event. Only a real sample clears the separate Hall retry delay. Do not
 * change the global SSC governor, client ABI or stream engine. */
static void hall_retry(ScClient *c,const char *reason) {
    hall_open(c);
    hall_step(FIND_HALL);
    hall.backoff=hall.backoff ? hall.backoff*2 : SC_ATTR_MS;
    if(hall.backoff>60000)hall.backoff=60000;
    hall.next=now(c)+hall.backoff;
    trace(c,reason,-1,"retry_ms",hall.backoff);
}
static void hall_failed(ScClient *c) {
    // A delayed failure for an earlier phase must not undo a valid event.
    if(hall.step==hall.request_step && hall.tries) {
        hall.sent=0;
        if(hall.tries>=SC_ATTR_TRIES)hall_retry(c,"Y700 Hall: request exhausted");
        else trace(c,"Y700 Hall: request failed",-1,"stage",hall.step);
    }
}
static int hall_lookup(ScClient *c,const SscSuidEvent *se) {
    const char *s=se->data_type;
    if(!(s[0]=='h' && s[1]=='a' && s[2]=='l' && s[3]=='l' && !s[4]))return 0;
    if(!c->up || !hall.subscribed)return 1;
    if(!se->count || (!se->suid[0].low && !se->suid[0].high)){
        if(hall.step!=FIND_HALL || hall.tries)hall_retry(c,"Y700 Hall: no SUID");
    }else{
        for(unsigned i=0;i<SC_TYPES;i++){
            if(c->sensor[i].found && ssc_suid_equal(&c->sensor[i].suid,&se->suid[0])){
                hall_retry(c,"Y700 Hall: conflicting SUID");
                return 1;
            }
        }
        const int different=!ssc_suid_equal(&hall.id,&se->suid[0]);
        if(different || (hall.step==FIND_HALL && hall.tries)){
            hall_open(c);
            if(different)hall.stamp=0;
            hall.id=se->suid[0];
            hall_step(ATTR_HALL);
            trace(c,"Y700 Hall: SUID found",-1,0,0);
        }
    }
    return 1;
}
static int hall_event(ScClient *c,const SscSuid *id,const SscEvent *ev) {
    if(!(hall.id.low || hall.id.high) || !ssc_suid_equal(&hall.id,id))return 0;
    if(!c->up || hall.step==FIND_HALL)return 1;
    if(ev->msg_id==SSC_MSG_ERROR_EVENT){
        ++c->errors;
        hall_retry(c,"Y700 Hall: SSC error");
    }else if(ev->msg_id==SSC_MSG_ATTR_EVENT){
        SscAttrs a;
        ssc_attrs_clear(&a);
        if(ssc_parse_attr_event(ev->payload,ev->length,&a)){
            ++c->malformed;
            hall_retry(c,"Y700 Hall: malformed attributes");
            return 1;
        }
        if(a.available==0 || a.stream_type!=SSC_STREAM_ON_CHANGE){
            hall_retry(c,"Y700 Hall: unavailable or missing stream type");
        }else if(hall.step==ATTR_HALL && hall.sent){
            hall_step(ARM_HALL);
            trace(c,"Y700 Hall: on-change supported",-1,0,0);
        }
    }else if(ev->msg_id==770 && (hall.step==LIVE_HALL || (hall.step==ARM_HALL && hall.sent))){
        int value=hall_value(ev);
        if(value<0){c->malformed++;return 1;}
        if(ev->timestamp<=hall.stamp)return 1;
        hall.stamp=ev->timestamp;
        if(hall.step!=LIVE_HALL)trace(c,"Y700 Hall: first event",-1,"near",value);
        hall_step(LIVE_HALL);
        hall.backoff=0;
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

static void hall_next(ScClient *c,uint64_t t) {
    if(hall.step==LIVE_HALL || t<hall.next || !sc_settled(c))return;
    if(hall.tries>=SC_ATTR_TRIES){
        // An on-change source can remain completely quiet until the first
        // magnet transition. Keep accepting that late sample during backoff.
        if(hall.step==ARM_HALL && hall.sent){
            hall.tries=0;
            hall.next=t+60000;
            trace(c,"Y700 Hall: waiting for first change",-1,0,0);
            return;
        }
        hall_retry(c,"Y700 Hall: event timeout");
        return;
    }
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
    hall.request_step=hall.step;
    hall.tries++;
    hall.next=t+SC_ATTR_MS;
    trace(c,lookup?"Y700 Hall: lookup":hall.step==ATTR_HALL?"Y700 Hall: attributes":"Y700 Hall: subscribe",
          -1,"attempt",hall.tries);
    if(!q || (lookup && !n) || c->ops->send(c->ops->context,qmi,q)){
        c->refused++;
        hall_failed(c);
        if(c->ops->result)c->ops->result(c->ops->context,0);
        return;
    }
    hall.sent=1;
    if(lookup)hall.subscribed=1;
    c->pending=1;
    c->pending_type=-1;
    c->pending_lookup=lookup;
    c->pending_txn=txn;
    c->sent_ms=t;
    c->requests++;
}
