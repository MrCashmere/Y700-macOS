// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "SpareSurfaceCredits.h"
#include "VideoStreamState.h"
#include <cassert>
#include <cstdio>
int main(){
    using Pool=y700::video::SpareSurfaceCredits<sm8750video::stream::Raws>;
    unsigned tested=0;
    for(unsigned n=0;n<=sm8750video::stream::Raws;++n) for(unsigned need=0;need<=1;++need) {
        Pool p;
        for(unsigned i=0;i<n;++i)assert(p.offer());
        assert(p.size()==n && p.available()==(n!=0));
        assert(p.claim(need)==(need && n!=0));
        assert(p.size()==n-unsigned(need && n!=0));++tested;
    }
    Pool p;unsigned ref=0;
    for(unsigned epoch=0;epoch<64;++epoch){
      for(unsigned i=0;i<256;++i){
        if(i%7<4){const bool ok=ref<sm8750video::stream::Raws;assert(p.offer()==ok);if(ok)++ref;}
        else {const bool need=i%3!=0;const bool ok=need&&ref;assert(p.claim(need)==ok);if(ok)--ref;}
        assert(p.size()==ref);++tested;
      }
      p.clear();ref=0;assert(!p.available());
    }
    std::printf("FC spare surface bounded offer/claim/clear: %u cases PASS\n",tested);
}
