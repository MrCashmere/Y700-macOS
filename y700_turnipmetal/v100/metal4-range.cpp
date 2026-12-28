// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "MetalRange.h"
#include <array>
#include <cassert>
#include <cstdio>
#include <cstring>
#include <limits>

using namespace y700::metal4;
int main()
{
    unsigned checks = 0;
    for(size_t n=0;n<=8;n++) for(size_t m=0;m<=8;m++)
    for(size_t i=0;i<=9;i++) for(size_t j=0;j<=9;j++)
    for(size_t len=0;len<=9;len++) for(bool same : {false,true}) {
        if(same && n!=m) continue;
        std::array<unsigned,10> src, dst;
        for(unsigned k=0;k<src.size();k++) {src[k]=k+1;dst[k]=k+101;}
        auto &target=same?src:dst;
        auto expected=target;
        const bool valid=i+len<=n && j+len<=m;
        if(valid) std::memmove(expected.data()+j,src.data()+i,len*sizeof(unsigned));
        size_t calls=0;
        bool ok=copyViews(n,m,i,j,len,same,[&](size_t from,size_t to) {
            assert(from<n && to<m);
            ++calls; target[to]=src[from];
        });
        assert(ok==valid && target==expected && calls==(valid && !(same && i==j) ? len : 0));
        ++checks;
    }
    constexpr auto max=std::numeric_limits<size_t>::max();
    static_assert(contains(max,max,0) && contains(max,max-1,1));
    static_assert(!contains(max,max,1) && !contains(max,1,max));
    static_assert(!contains(0,1,0) && contains(0,0,0));
    static_assert(transfer(max,max,max-4,max-3,3,true).reverse);
    static_assert(!transfer(max,max,max-4,max-3,4,true).allowed);
    size_t calls=0;
    assert(!copyViews(8,8,max,0,2,true,[&](auto,auto){++calls;}));
    assert(!copyViews(8,8,0,1,max,true,[&](auto,auto){++calls;}));
    assert(copyViews(max,max,max,max,0,true,[&](auto,auto){++calls;}) && !calls);
    std::printf("PASS Metal4 FC range plans: %u copy combinations, overflow and empty cases\n",checks);
}
