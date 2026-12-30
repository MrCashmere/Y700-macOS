// SPDX-License-Identifier: LicenseRef-MITNC-1.1
// Synthetic PCM16/FIFO only. Never opens audio devices or a recording stream.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <strings.h>
#include <limits>
#include <vector>
#include "OutputVolume.h"
#include "Sm8750Audio/AudioCapture.h"

#include "capture.inc" // extracted exact FC state fields and three production functions

static unsigned long long checks=0, mismatches=0;
#define EXPECT(x) do { ++checks; if (!(x)) { std::fprintf(stderr,"invariant at %d failed\n", __LINE__); std::abort(); } } while(0)

static int gainFor(unsigned raw) {
    return raw ? int(std::llround(32767.0*std::pow(10.0,(-36.0+raw*0.36)/20.0))) : 0;
}
static int oracle(int16_t value, int gain) {
    int64_t n=int64_t(value)*gain;
    return n<0 ? -int((-n+16383)/32767) : int((n+16383)/32767);
}
static void load(unsigned start, unsigned count,unsigned firstSample) {
    rd=start;frames=count;wr=(start+count)%fifoFrames;
    for(unsigned frame=0;frame<count;++frame)
        for(unsigned ch=0;ch<channels;++ch)
            fifo[(rd+frame)%fifoFrames][ch]=int16_t(-32768+int(firstSample+frame*channels+ch));
}
int main() {
    std::vector<int16_t> dest(fifoFrames*channels+4,1234);
    // Every raw gain and every PCM16 value through real popLocked, including
    // both signs/extremes, with wrap at a nontrivial frame offset.
    want=false; requestLocked(true);
    for(unsigned raw=0;raw<=100;++raw) {
        controlLocked(int(raw),0);
        int gain=gainFor(raw);
        EXPECT(sm8750_audio_input_q15(raw)==gain);
        for(unsigned half=0;half<2;++half) {
            load(raw%2==0?fifoFrames-3:73,fifoFrames,half*32768);
            unsigned initial=rd;
            EXPECT(popLocked(dest.data(),fifoFrames)==fifoFrames);
            EXPECT(rd==initial && frames==0 && popLocked(dest.data(),1)==0);
            EXPECT(dest[dest.size()-4]==1234 && dest.back()==1234);
            for(unsigned i=0;i<32768;++i) {
                int16_t v=int16_t(-32768+int(half*32768+i));
                ++checks;
                mismatches += dest[i]!=oracle(v,gain);
            }
        }
    }
    // Boundary state is a separate strict invariant: no read when not wanted,
    // zero count, FIFO shortage, two-segment wrap, saturated request, untouched
    // remainder, and mute preserving the control's underlying gain.
    requestLocked(false);
    load(1,2,0);
    std::fill(dest.begin(),dest.end(),1234);
    EXPECT(popLocked(dest.data(),2)==0 && frames==2 && rd==1 && dest[0]==1234);
    requestLocked(true);
    EXPECT(frames==0 && rd==0 && wr==0);
    load(fifoFrames-1,3,0);
    controlLocked(200,1);
    EXPECT(level==100 && mute);
    controlLocked(-1,-1);
    EXPECT(level==100 && mute);
    EXPECT(popLocked(dest.data(),0)==0 && frames==3);
    EXPECT(popLocked(dest.data(),2)==2 && frames==1 && rd==1);
    EXPECT(dest[0]==0 && dest[3]==0 && dest[4]==1234);
    controlLocked(-1,0);
    EXPECT(popLocked(dest.data(),10)==1 && frames==0 && rd==2);
    EXPECT(dest[0]==-32764 && dest[1]==-32763);
    EXPECT(dest[4]==1234);
    // Changing the control must apply to the next unread sample, including a wrapped FIFO.
    unsigned long long transitionChecks=0,transitionBad=0;
    for(unsigned start:{0u,7u,fifoFrames-2}) for(unsigned split:{1u,3u,8u})
    for(unsigned first:{0u,1u,41u,99u,100u}) for(unsigned second:{0u,17u,65u,100u})
    for(unsigned muted=0;muted<4;++muted){
        const unsigned wanted=13;load(start,wanted,32756);
        std::fill(dest.begin(),dest.begin()+wanted*channels+2,1234);
        controlLocked(int(first),int(muted&1));EXPECT(popLocked(dest.data(),split)==split);
        controlLocked(int(second),int((muted>>1)&1));EXPECT(popLocked(dest.data()+split*channels,wanted)==wanted-split);
        EXPECT(frames==0 && rd==(start+wanted)%fifoFrames && dest[wanted*channels]==1234);
        for(unsigned i=0;i<wanted*channels;++i){
            bool head=i<split*channels;int gain=(muted&(head?1:2))?0:gainFor(head?first:second);
            ++transitionChecks;transitionBad+=dest[i]!=oracle(int16_t(-12+int(i)),gain);
        }
    }
    checks+=transitionChecks;mismatches+=transitionBad;
    requestLocked(false); EXPECT(!want && frames==0);
    std::printf("{\"checks\":%llu,\"sample_mismatches\":%llu,\"transition_checks\":%llu,\"transition_mismatches\":%llu}\n",checks,mismatches,transitionChecks,transitionBad);
    return mismatches==0 ? 0 : 2;
}
