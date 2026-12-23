// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "power.h"
#include <cassert>
#include <cstdio>
#include <initializer_list>
using namespace y700power;
using namespace sm8750policy;
int main() {
    for (Screen sc: {Screen::unknown,Screen::on,Screen::off})
    for (bool sleep: {false,true}) for(bool enabled: {false,true})
    for (auto result: {0u,pass,0xe00002bcu}) {
        Inputs in{};
        in.sleepOn=sleep; in.screen=sc;
        bool active = result==pass && enabled && !sleep && sc==Screen::on;
        assert(decision(result,in,enabled)==(active?idleDisplay:result));
        for (int keys=0;keys<=6;keys+=2) for(int fail=0;fail<=3;fail++) {
            uint8_t out[5]={};int n=0, delay=0;
            press(uint8_t(keys | (active?modifiers:power)),[&](uint8_t v){
                assert(n<3); out[n++]=v; return n!=fail;
            },[&](unsigned ms){delay+=ms;});
            out[n++]=keys;
            assert(out[n-1]==keys);
            if (!active || keys) {
                assert(n==2 && out[0]==(keys|1) && !delay);
            } else {
                assert(out[0]==0x30);
                if (fail==1) assert(n==2 && !delay);
                else {
                    assert(out[1]==0x38);
                    if(fail==2) assert(n==3 && delay==25);
                    else assert(n==4 && out[2]==0x30 && delay==80);
                }
            }
        }
    }
    puts("PASS 576 display, policy, volume, release and error cases");
}
