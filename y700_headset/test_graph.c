// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include <assert.h>
#include <stdio.h>
#include "AudioSequence.h"
static unsigned data[512];
static int has(unsigned n, unsigned value) {
    for (unsigned i=0;i<n/4;++i) if(data[i]==value) return i;
    return -1;
}
int main(void) {
    unsigned count;
    const ArStep *steps=y700_hp_steps(&count);
    ArSpeakerPlan p;
    ar_speaker_defaults(&p);
    p.slots.bits=16;
    ArSeq seq;
    ar_seq_init(&seq,steps,count,1,2,100,&p);
    assert(count==14 && steps[13].local && steps[13].undo_local);
    for(unsigned i=0;i<13;++i) {
        unsigned n=steps[i].build(&seq,(uint8_t *)data,sizeof(data),100+i);
        if (i==8) continue; // no DMA memory in a host-only test
        assert(n && (data[0]>>8)==n && data[4]==100+i);
        if(!i) assert(has(n,0x07001023)>0 && has(n,0x0700100a)<0);
        if(i==3) {
            int at=has(n,0x08001063);
            assert(at>0 && data[at+3]==1 && data[at+4]==1 && data[at+5]==3);
            assert(data[14]==48000 && data[15]==0x20010);
            assert(!steps[i].build(&seq,(uint8_t *)data,n-1,100+i));
        }
    }
    ArMicPlan mic;
    ar_mic_defaults(&mic);
    for(unsigned channels=1;channels<=2;++channels) {
        mic.device.channels=mic.stream.channels=channels;
        mic.channel_mask=(1u<<channels)-1;
        unsigned n=ar_config_mic_device((uint8_t *)data,sizeof(data),1,1,&mic.device,mic.channel_mask);
        int at=has(n,0x08001063);
        assert(at>0 && data[at+3]==1 && data[at+4]==4 && data[at+5]==mic.channel_mask);
        assert((data[15]>>16)==channels);
        assert(ar_config_capture_stream((uint8_t *)data,sizeof(data),1,1,&mic.stream));
    }
    puts("PASS AudioReach RX0 stereo, TX3 mono + stereo, packet capacities");
}
