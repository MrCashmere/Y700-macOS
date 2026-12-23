// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "Pointer.h"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include "frame.h"
using namespace y7;
constexpr Y7Rect k{461,315,1059,595};
static Finger at(unsigned x,unsigned y,uint8_t id=1) {
    return {id,0,int32_t((Y7_H-y)*maxX/Y7_H),int32_t(x*maxY/Y7_W)};
}
int main(){
    assert(y7frame("{{461, 357}, {598, 280}}")==y7pack(k));
    for(auto p:{"{{461,357},{598,280","{{461,357},{598,280}} bad",
                "{{nan,0},{42,52}}","{{0,-1},{42,52}}","{{0,0},{1521,952}}",""})
        assert(y7frame(p)==Y7_TAG);
    assert(!y7valid({}) && !y7valid({0,0,1600,900}) && !y7valid({30,30,20,20}));
    assert(!fresh(11,0)&&!fresh(1,2)&&fresh(Y7_TTL_NS,1)&&!fresh(Y7_TTL_NS+1,1));
    assert(intercept(k,at(480,500)) && !intercept(k,at(760,630)));
    assert(inside(k,raw(at(760,630))));
    assert(!intercept(k,at(1150,475)) && !intercept({},at(760,476)));
    unsigned long total=0;
    for(Y7Rect r:{k,Y7Rect{461,315,1059,638},Y7Rect{84,586,682,909},Y7Rect{380,700,1520,952}}) {
        auto restored=y7unpack(y7pack(r));
        assert(!memcmp(&r,&restored,sizeof r));
        for(int i=0;i<=int(maxX);i++)for(int j=0;j<=int(maxY);j++) {
            Finger f{1,0,i,j};
            auto v=landscape(raw(f));
            double x=j*1520./3039,y=(1903-i)*952./1903;
            double dx=x-v.x*1520./32767,dy=y-v.y*952./32767;
            assert(dx>=-1e-9&&dx<0.047 && dy<=1e-9&&dy>-.030);
            // Independent check on normalized axes, including range endpoints.
            double u=int(i*32767./1903)/32767.,w=int(j*32767./3039)/32767.;
            auto within=[&](double a,double b) {
                return a>=r.left&&(a<r.right || (a==1520 && r.right==1520)) &&
                       b>=r.top&&(b<r.bottom || (b==952 && r.bottom==952));
            };
            assert(intercept(r,f,0)==within(1520*u,952*w));
            assert(intercept(r,f,1)==within(1520*(1-w),952*u));
            assert(intercept(r,f,2)==within(1520*(1-u),952*(1-w)));
            assert(intercept(r,f,3)==within(1520*w,952*(1-u)));
            total+=4;
        }
    }
    Router s{};
    Finger f[4]={at(760,475),at(100,200,2),at(740,600,3),at(100,850,4)};
    Batch b=s.route(f,4,k);
    assert(b.start && b.hold && !b.end && b.size==3 && b.direct[0].id==2 &&
           b.direct[1].id==3 && b.direct[2].id==4);
    Pointer ptr{};
    unsigned sequence=0,n=0;
    auto send=[&](const uint8_t *p,unsigned count){
        assert(p[0]==2 && count==6 && (p[1]==0||p[1]==2||p[1]==3) && p[3]<128 && p[5]<128);
        sequence=sequence*10+1+(p[1]&1);n++;return true;
    };
    ptr.apply(b,send);
    assert(ptr.pressed && sequence==12);
    f[0]=at(1250,300); f[1]=at(730,535,2);
    b=s.route(f,3,k);
    assert(!b.start && b.hold && b.size==2 && b.direct[0].id==2 && b.direct[1].id==3);
    ptr.apply(b,send);
    assert(sequence==122);
    b=s.route(f+1,2,k);
    ptr.apply(b,send);
    assert(!ptr.pressed&&b.end&&sequence==1221 && b.size==2);
    b=s.route(f+1,2,k);assert(!b.start && !b.hold && b.size==2);
    s.route(nullptr,0,k);
    auto h=at(760,580);
    b=s.route(&h,1,k);assert(b.start && !b.size);
    ptr.apply(b,send);
    b=s.route(&h,1,{});assert(b.end && !b.size);
    ptr.apply(b,send);
    assert(!ptr.pressed && !s.route(&h,1,k).size);
    s.route(nullptr,0,k);
    assert(s.route(&h,1,{}).size==1 && s.route(&h,1,k).size==1);
    s.route(nullptr,0,k);
    h.palm=1;
    assert(s.route(&h,1,k).size==1);
    s.route(nullptr,0,k);
    h.palm=0;
    ptr.apply(s.route(&h,1,k),send);
    assert(ptr.pressed);
    int attempts=0;
    ptr.release([&](const uint8_t*,unsigned){return ++attempts>1;});
    assert(!ptr.pressed&&attempts==2);
    assert(mouse[6]==0x85 && mouse[7]==2 && n==9);
    printf("PASS %lu positions across four angles, visible keyboard only, mixed contacts, drag, expiry, release retry\n",total);
}
