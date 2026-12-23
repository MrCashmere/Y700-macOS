// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "ChargeReading.h"
#include <assert.h>
#include <inttypes.h>
#include <stdio.h>
int main(int argc, char **argv) {
    assert(chargeReading(true,8679,12,104,20719).mw == 20719);
    assert(chargeReading(true,1042,12,13,14861).source == MeterCell);
    assert(chargeReading(true,8151,9,73,-1600).source == MeterUnknown);
    assert(chargeReading(true,9000,2100,18900,15000).source == MeterInput);
    assert(chargeReading(true,9000,2100,18900,20000).source == MeterCell);
    assert(chargeReading(false,0,0,0,25121).source == MeterUnknown);
    assert(chargeReading(true,5000,20,100,-3000).source == MeterInput);
    assert(chargeReading(true,0,0,0,0).source == MeterUnknown);
    for(int k=1;k<argc;k++) {
        FILE *f=fopen(argv[k],"r");
        assert(f);
        unsigned i,kind,mv,ma,n=0,counts[3]={0};
        uint64_t pin;
        int64_t cell;
        while (fscanf(f,"%u%u%u%u%" SCNu64 "%" SCNd64,&i,&kind,&mv,&ma,&pin,&cell)==6) {
            assert(i==n++);
            ChargeReading r=chargeReading(kind!=0,mv,ma,pin,cell);
            counts[r.source]++;
            if (k==3 && i>=50 && i<=83) {
                assert(r.source==MeterCell && r.mw>=33900 && r.mw<=34800);
            }
            if (k==4 && i>=46 && i<=70)
                assert(r.source==MeterCell && r.mw>=34500 && r.mw<=35500);
            if (kind==8 && mv>=3000 && ma>15 && cell<=0)
                assert(r.source==MeterInput && r.mw==pin);
            if (!kind) assert(!r.mw && r.source==MeterUnknown);
            if (kind==1 && cell<=0) assert(r.source==MeterInput && r.mw==pin);
            if (kind==8 && (mv<3000 || ma<=15)) {
                if (cell>0) assert(r.source==MeterCell && r.mw==(uint64_t)cell);
                else assert(r.source==MeterUnknown && r.mw==0);
            }
        }
        assert(feof(f) && n>0);
        if (k==1) assert(n==139);
        if (k==2) assert(n==132);
        if (k==3) assert(n==98);
        if (k==4) assert(n==84);
        fclose(f);
        printf("PASS %u readings: %u input, %u net battery, %u offline/unavailable\n",
               n,counts[MeterInput],counts[MeterCell],counts[MeterUnknown]);
    }
    return 0;
}
