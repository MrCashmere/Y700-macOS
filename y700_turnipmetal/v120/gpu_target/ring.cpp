// SPDX-License-Identifier: LicenseRef-MITNC-1.1
// Real S120 NativeAdrenoRing and PM4 functions; the command processor and IRQ
// are replaced by in-process arrays. Never opens or addresses a device.
#include "NativeAdrenoRing.h"
#include <array>
#include <cassert>
#include <cstdio>
#include <vector>
struct Model {
    unsigned barriers=0, wakes=0, registerCalls=0;
    static int write(void *v,uint32_t,uint32_t){++static_cast<Model*>(v)->registerCalls;return 1;}
    static int read(void *v,uint32_t,uint32_t*){++static_cast<Model*>(v)->registerCalls;return 1;}
    static int barrier(void *v){++static_cast<Model*>(v)->barriers;return 0;}
    static IOReturn more(void *v){++static_cast<Model*>(v)->wakes;return kIOReturnSuccess;}
};
int main() {
    unsigned traces=0,submitted=0;
    for(unsigned words:{2048u,4096u,8192u})for(unsigned start:{0u,UINT32_MAX-1})for(unsigned length:{1u,7u,64u}) {
        Model m;NativeAdrenoRing ring;
        const NativeAdrenoRingIo io{&m,Model::write,Model::read,Model::barrier,nullptr,nullptr,nullptr,Model::more,&m};
        std::vector<uint32_t> storage(words),input(length,0);std::array<uint32_t,16> ptrs{};
        NativeAdrenoRingSwitch sw{};sw.first=start;
        assert(ring.attach(&io,storage.data(),4*storage.size(),0x100000,ptrs.data(),4*ptrs.size(),0x200000,sw)==kIOReturnSuccess);
        assert(!ring.writeIndex() && ring.completed()==start && m.registerCalls==0);
        unsigned expected=start,place=0,count=0;
        while(true) {
            uint32_t issued=0;
            auto status=ring.submit(input.data(),input.size(),&issued);
            const unsigned size=length+NativeAdrenoRingFenceWords;
            if(size+NativeAdrenoRingGapWords>words-place) {
                assert(status==kIOReturnBusy && !issued && ring.writeIndex()==place);break;
            }
            expected=(expected==UINT32_MAX)?1:expected+1;place+=size;++count;
            assert(!status && issued==expected && ring.completed()==start && ring.writeIndex()==place);++submitted;
        }
        // Only the modeled CP advances the read pointer and fence. Publication
        // above was not a completion or an image-presented observation.
        ptrs[0]=place;ptrs[1]=expected;assert(ring.completed()==expected);
        uint32_t issued=0;
        assert(!ring.submit(input.data(),input.size(),&issued));++submitted;
        assert(issued==(expected==UINT32_MAX?1:expected+1));
        assert(ring.writeIndex()==((place+length+NativeAdrenoRingFenceWords)&(words-1)));
        assert(ring.completed()==expected && ring.lastSubmitted()==issued && m.wakes==count+1);
        assert(!ring.recover() && !ring.writeIndex() && ring.completed()==issued && !ring.poisoned());
        assert(m.registerCalls==0 && m.barriers>=m.wakes);++traces;
    }
    std::printf("A830 NativeAdrenoRing: %u traces, %u successful synthetic submissions, no register IO\n",traces,submitted);
}
