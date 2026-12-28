// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "AudioPcm.h"
#include <cassert>
#include <cstdio>
#include <type_traits>
template<class P>using pullType=uint32_t (*)(void*,P,uint32_t,uint64_t);
static_assert(std::is_same_v<decltype(Sm8750PcmTransport::play),uint32_t(*)(void*,const int16_t*,uint32_t)>);
static_assert(std::is_same_v<decltype(Sm8750PcmTransport::control),void(*)(void*,int,int)>);
#if V100_AUDIO
static_assert(std::is_same_v<decltype(Sm8750OutputSink::pull),pullType<void*>>);
using sample=int32_t; using buffer=void*;
#else
static_assert(std::is_same_v<decltype(Sm8750OutputSink::pull),pullType<int16_t*>>);
using sample=int16_t; using buffer=int16_t*;
#endif
static uint32_t deliver(void*,buffer dest,uint32_t frames,uint64_t time) {
    assert(frames==2 && time==37);
    auto dst=static_cast<sample*>(dest);
    for(unsigned i=0;i<frames*2;i++)dst[i]=sample(i+1);
    return frames;
}
int main(){
    sample data[6]={91,0,0,0,0,92};Sm8750OutputSink sink{};sink.pull=deliver;
    assert(sink.pull(nullptr,data+1,2,37)==2);
    assert(data[0]==91 && data[5]==92 && data[1]==1 && data[4]==4);
    std::printf("PASS PCM source callback contract and bounded mock frames (%zu bytes per sample); no HAL/physical speaker\n",sizeof(sample));
}
