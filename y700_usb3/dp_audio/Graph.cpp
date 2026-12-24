// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "Graph.h"

namespace y700dpa {
namespace {
constexpr ArFormat stereo{48000,16,2};
constexpr uint8_t device[]={
#include "DpGraph.inc"
};
static_assert(sizeof(device)+16+GPR_HEADER_BYTES==GPR_MAX_PACKET);
static_assert(__BYTE_ORDER__==__ORDER_LITTLE_ENDIAN__);

// Encode an in-band APM payload through the project's bounded GPR codec.
uint32_t apm(const ArSeq *s,uint8_t *out,uint32_t cap,uint32_t token,
             uint32_t opcode,const void *body,unsigned size) {
    struct Payload { uint32_t header[4]; uint8_t data[sizeof(device)]; };
    if (size>sizeof(device)) return 0;
    Payload p{{0,0,0,size},{}};
    for (unsigned i=0;i<size;i++) p.data[i]=static_cast<const uint8_t *>(body)[i];
    GprPacket packet{};
    packet.src_domain=GPR_DOMAIN_APPS; packet.dst_domain=GPR_DOMAIN_ADSP;
    packet.src_port=s->port; packet.dst_port=AR_APM_IID;
    packet.token=token; packet.opcode=opcode;
    return gpr_encode(out,cap,&packet,&p,16+size);
}
uint32_t openDp(const ArSeq *s,uint8_t *o,uint32_t c,uint32_t t) {
    return apm(s,o,c,t,AR_OP_GRAPH_OPEN,device,sizeof(device));
}
uint32_t logDp(const ArSeq *s,uint8_t *o,uint32_t c,uint32_t t) {
    constexpr uint32_t fields[]={dpLogger,0x08001031,12,0,AR_LOG_CODE_DEVICE,1,0};
    return apm(s,o,c,t,AR_OP_SET_CFG,fields,sizeof(fields));
}
uint32_t formatDp(const ArSeq *s,uint8_t *o,uint32_t c,uint32_t t) {
    // HW_EP_MF, frame size factor, DISPLAY_PORT_INTF_CFG. Padded to 8 bytes.
    // SST on DPTX0, FL/FR channel allocation zero.
    constexpr uint32_t fields[]={
        dpSink,0x08001017,16,0,stereo.rate,(channels<<16)|stereo.bits,1,0,
        dpSink,0x08001018, 8,0,1,0,
        dpSink,0x08001154,16,0,0,0,0,0
    };
    return apm(s,o,c,t,AR_OP_SET_CFG,fields,sizeof(fields));
}
uint32_t openStream(const ArSeq *s,uint8_t *o,uint32_t c,uint32_t t) {
    return ar_open_playback_stream_to(o,c,s->port,t,dpInput);
}
uint32_t memoryFormat(const ArSeq *s,uint8_t *o,uint32_t c,uint32_t t) {
    return ar_config_playback_shmem(o,c,s->port,t,&stereo);
}
uint32_t streamFormat(const ArSeq *s,uint8_t *o,uint32_t c,uint32_t t) {
    return ar_config_playback_stream(o,c,s->port,t,&stereo);
}
uint32_t streamLog(const ArSeq *s,uint8_t *o,uint32_t c,uint32_t t) {
    return ar_config_playback_logger(o,c,s->port,t);
}
uint32_t mapBuffer(const ArSeq *s,uint8_t *o,uint32_t c,uint32_t t) {
    return ar_map(o,c,s->port,t,static_cast<const Graph *>(s->context)->address,mapBytes);
}
uint32_t unmapBuffer(const ArSeq *s,uint8_t *o,uint32_t c,uint32_t t) {
    return s->handle ? ar_unmap(o,c,s->port,t,s->handle) : 0;
}
template<uint32_t op,uint32_t id>
uint32_t command(const ArSeq *s,uint8_t *o,uint32_t c,uint32_t t) {
    return ar_graph_command(o,c,s->port,t,op,id);
}
constexpr ArStep step(const char *name,ArBuild fn,uint32_t op=AR_OP_SET_CFG,
                      ArBuild undo=nullptr,uint32_t reverse=0,int answer=ArBasicResult) {
    return {name,fn,op,answer,nullptr,undo,reverse,ArBasicResult,nullptr,0};
}
constexpr ArStep path[]={
    step("DP Rx",openDp,AR_OP_GRAPH_OPEN,command<AR_OP_GRAPH_CLOSE,deviceGraph>,AR_OP_GRAPH_CLOSE),
    step("DP logger",logDp),
    step("DPTX0 stereo",formatDp),
    step("PCM playback",openStream,AR_OP_GRAPH_OPEN,command<AR_OP_GRAPH_CLOSE,AR_SG_PLAY>,AR_OP_GRAPH_CLOSE),
    step("PCM memory",memoryFormat),
    step("PCM converter",streamFormat),
    step("PCM logger",streamLog),
    step("map",mapBuffer,AR_OP_MEM_MAP,unmapBuffer,AR_OP_MEM_UNMAP,ArMapped),
    step("prepare DP",command<AR_OP_GRAPH_PREPARE,deviceGraph>,AR_OP_GRAPH_PREPARE),
    step("prepare PCM",command<AR_OP_GRAPH_PREPARE,AR_SG_PLAY>,AR_OP_GRAPH_PREPARE),
    step("start DP",command<AR_OP_GRAPH_START,deviceGraph>,AR_OP_GRAPH_START,
         command<AR_OP_GRAPH_STOP,deviceGraph>,AR_OP_GRAPH_STOP),
    step("start PCM",command<AR_OP_GRAPH_START,AR_SG_PLAY>,AR_OP_GRAPH_START,
         command<AR_OP_GRAPH_STOP,AR_SG_PLAY>,AR_OP_GRAPH_STOP)
};
} // namespace

bool Graph::init(const Buffer &b,uint32_t token) {
    if (!b.cpu || (uintptr_t(b.cpu)&1) || b.iova!=pcmIova || b.size<mapBytes ||
        b.size>playbackBytes || ar_dsp_address(b.iova,0x1001,&address))
        return false;
    ar_seq_init(&seq,path,sizeof(path)/sizeof(path[0]),AR_PORT_APM,AR_PORT_PRM,token,this);
    return true;
}
bool Graph::aboutToStartDevice() const {
    return seq.state==ArSeqIdle && seq.done<seq.count &&
           seq.steps[seq.done].opcode==AR_OP_GRAPH_START && seq.done+2==seq.count;
}
} // namespace y700dpa
