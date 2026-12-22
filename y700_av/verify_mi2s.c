// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "AudioSequence.h"
#include <assert.h>
#include <stdio.h>
static uint32_t words[512];
static uint8_t *data=(uint8_t*)words;
int main(void) {
    ArSpeakerPlan p={0};
    ar_speaker_defaults(&p);
    assert(p.stream.bits==16 && p.stream.channels==4);
    assert(p.slots.channels==2 && p.slots.bits==32 && p.slots.rate==48000);
    unsigned n=ar_open_speaker_device(data,sizeof(words),1,1);
    int sink=0;
    for(unsigned i=0;i<n/4;i++){
        if(words[i]==0x0700100a && words[i+1]==AR_IID_SPK_TDM)sink++;
        assert(words[i]!=0x0700100e);
    }
    assert(sink==1);
    n=ar_config_speaker_tdm(data,sizeof(words),1,2,&p.tdm,&p.slots);
    assert(n==128 && words[9]==n-40 && words[11]==0x08001019);
    assert(words[14]==0 && words[15]==1 && words[16]==0x10002);
    assert(words[22]==48000 && words[23]==0x20020 && words[30]==1);
    assert(!ar_config_speaker_tdm(data,127,1,2,&p.tdm,&p.slots));
    n=ar_config_speaker_mfc(data,sizeof(words),1,3,&p.slots);
    assert(n==68 && words[14]==48000 && words[15]==0x20020 && words[16]==0x20001);
    n=ar_prm_clock(data,sizeof(words),1,4,AR_CLK_SEC_TDM_IBIT,AR_TDM_BIT_CLOCK);
    assert(n==76 && words[15]==0x102 && words[16]==3072000);
    puts("PASS secondary MI2S, SD1, stereo FL/FR 48 kHz 32 bit, clock 3.072 MHz");
}
