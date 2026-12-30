// SPDX-License-Identifier: LicenseRef-MITNC-1.0
// Portable synthetic data only. No device, IPC, or framework calls.
#include <algorithm>
#include <array>
#include <barrier>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <numeric>
#include <thread>
#include <vector>
#include "ErhaiCameraAf.h"
#include "EldenSharpness.h"
#include "ErhaiCameraIsp.h"
#include "CameraLease.h"
#include "Sm8750VideoVTSurface.h"
#include "Sm8750VideoVTContract.h"

unsigned n[171]{}, bad[171]{};
void ck(unsigned r,bool pass){++n[r];if(!pass){++bad[r];if(bad[r]<4)std::cerr<<"R"<<r<<" failed #"<<n[r]<<"\n";}}
using namespace sm8750camera;

void focus() {
  // Calibration interval setup, including too-small and out-of-range inputs.
  for(unsigned a:{0u,100u,500u,990u,1024u,65535u})
  for(unsigned b:{0u,100u,501u,533u,760u,1023u,65535u}) {
    ErhaiAfController f;std::memset(&f,0x9b,sizeof f);
    erhaiAfInit(&f,a,b,7);
    unsigned x=a<=1023?a:120,y=b<=1023?b:760;
    if(y<=x+32){x=120;y=760;}
    ck(151,f.infDac==x&&f.macroDac==y&&f.curDac==(x+y)/2&&f.bestDac==f.curDac);
    ck(151,f.phase==kErhaiAfIdle&&f.settleFrames==7&&!f.settleRemain&&!f.bestScore&&!f.lockCount);
  }
  // Manual mode must never auto-trigger regardless of valid scene changes.
  for(unsigned dac:{0u,1u,799u,1023u,1024u,65535u,~0u}){
    ErhaiAfController f{};erhaiAfInit(&f,120,760,2);erhaiAfTrigger(&f);
    ck(152,erhaiAfSetManual(&f,dac)==std::min(dac,1023u));
    for(unsigned i=0;i<40;++i){uint16_t out=0xa55a;
      ck(152,!erhaiAfUpdate(&f,i*i*177,i*20,&out)&&out==0xa55a&&f.phase==kErhaiAfManual&&f.curDac==std::min(dac,1023u));
    }
  }
  // Mechanical settle and pre-measurement exposure must not contaminate the coarse peak.
  for(unsigned settle:{0u,1u,2u,6u,12u})for(unsigned end:{320u,760u,1000u}) {
    ErhaiAfController f{};erhaiAfInit(&f,120,end,settle);
    uint16_t out=0;ck(153,erhaiAfUpdate(&f,42,100,&out)==1&&out==120);
    unsigned step=std::clamp((end-120)/10,32u,96u),position=120,maxScore=0;
    for(unsigned i=0;position+step<=end;++i,position+=step){
      for(unsigned j=0;j<settle;++j){
        out=0xa55a;ck(153,!erhaiAfUpdate(&f,10000000,1023,&out)&&out==0xa55a&&f.bestScore==maxScore&&f.curDac==position);
      }
      unsigned score=1+i*100;maxScore=score;
      ck(153,erhaiAfUpdate(&f,score,300,&out)==1&&out==position+step&&f.bestScore==maxScore&&f.bestDac==position);
    }
  }
  // Locked hysteresis: exact thresholds, reset interrupted streak, then re-trigger.
  for(unsigned score:{74u,75u,76u,100u,144u,145u,146u})
  for(unsigned lum:{77u,78u,79u,100u,121u,122u,123u})
  for(unsigned streak:{0u,2u,4u}) {
    ErhaiAfController f{};erhaiAfInit(&f,120,760,2);f.phase=kErhaiAfLocked;f.lockedScore=100;f.lockedLuma=100;
    const bool change=score<75||score>145||lum<78||lum>122;
    uint16_t out=0;
    for(unsigned i=0;i<streak;++i)ck(154,!erhaiAfUpdate(&f,1,100,&out));
    ck(154,!erhaiAfUpdate(&f,100,100,&out)&&f.retrigStreak==0);
    for(unsigned i=0;i<5;++i){bool retrig=change&&i==4;
      ck(154,(erhaiAfUpdate(&f,score,lum,&out)!=0)==retrig);
      ck(154,f.phase==(retrig?kErhaiAfCoarseSweep:kErhaiAfLocked));
    }
  }
  // Cooldown raises reference sharpness but cannot commit new moves.
  for(unsigned initial:{0u,50u,100u})for(unsigned lum:{0u,50u}){
    ErhaiAfController f{};erhaiAfInit(&f,120,760,2);f.phase=kErhaiAfLocked;f.cooldownRemain=15;f.lockedScore=initial;f.lockedLuma=lum;
    unsigned peak=initial;
    for(unsigned i=0;i<15;++i){unsigned score=(i*79)%121;peak=std::max(peak,score);uint16_t out=0xbeef;
      ck(155,!erhaiAfUpdate(&f,score,30+i,&out)&&out==0xbeef&&f.phase==kErhaiAfLocked);
      ck(155,f.lockedScore==peak&&f.lockedLuma==(lum?lum:30)&&f.cooldownRemain==14-i&&f.retrigStreak==0);
    }
  }
  // Analytic plane f(x,y)=b+ax+cy. The same-phase finite difference is exactly 4*a,4*c.
  for(unsigned w:{8u,20u,40u})for(unsigned h:{8u,18u,30u})
  for(unsigned a:{0u,1u,7u})for(unsigned b:{0u,2u,5u})for(unsigned th:{0u,1u,6u,17u,2000u}){
    std::vector<uint16_t> p(w*h);for(unsigned y=0;y<h;++y)for(unsigned x=0;x<w;++x)p[y*w+x]=20+a*x+b*y;
    unsigned mean=0;auto got=erhaiIspFocusScoreLinearScalar(p.data(),w,h,0,0,w,h,th,&mean);
    unsigned threshold=std::min(th,1023u),gx=4*a>threshold?4*a-threshold:0,gy=4*b>threshold?4*b-threshold:0;
    ck(156,got==256ull*(gx*gx+gy*gy));
    // sample rows 2,4,...h-4 and columns 2...w-3
    ck(156,mean==20+(a*(w-1)+b*(h-2))/2);
  }
  // Arbitrary ordinary ROI and boundary clipping, independent enumeration over legal pixel centers.
  for(unsigned x0:{0u,1u,3u,10u,25u})for(unsigned y0:{0u,2u,5u,15u,25u})
  for(unsigned rw:{3u,4u,8u,20u})for(unsigned rh:{3u,4u,8u,20u}){
    constexpr unsigned w=20,h=18;std::array<uint16_t,w*h> p{};
    for(unsigned y=0;y<h;++y)for(unsigned x=0;x<w;++x)p[y*w+x]=(x*x+17*y)%1024;
    uint64_t sum=0,energy=0,count=0;unsigned mean=123;
    if(rw>=4&&rh>=4)for(unsigned y=2;y+2<h;++y)for(unsigned x=2;x+2<w;++x){
      unsigned ymin=std::max(2u,y0);
      if(x<x0||x>=x0+rw||y<ymin||y>=y0+rh||(y-ymin)%2)continue;
      int gx=std::abs(int(p[y*w+x+2])-int(p[y*w+x-2]));
      int gy=std::abs(int(p[(y+2)*w+x])-int(p[(y-2)*w+x]));
      gx=std::max(0,gx-6);gy=std::max(0,gy-6);
      sum+=p[y*w+x];energy+=gx*gx+gy*gy;++count;
    }
    auto got=erhaiIspFocusScoreLinearScalar(p.data(),w,h,x0,y0,rw,rh,6,&mean);
    ck(157,got==(count?energy*256/count:0)&&mean==(count?sum/count:0));
  }
}
void camera(){
  // A three-slot snapshot must lease earliest ready regardless of mixed slot state.
  for(unsigned bits=0;bits<64;++bits){
    std::array<unsigned,3> order{0,1,2};
    do{
      LiveSlotState states[3];Sm8750CameraLiveFrame frame[3]{};
      unsigned expected=3;
      for(unsigned i=0;i<3;++i){states[i]=LiveSlotState((bits>>(i*2))&3);frame[i].sequence=order[i]+50;}
      for(unsigned age: {50u,51u,52u})for(unsigned i=0;i<3;++i)if(expected==3&&states[i]==slotReady&&frame[i].sequence==age)expected=i;
      auto before=std::array{states[0],states[1],states[2]};
      ck(158,leaseOldest(states,frame)==expected);
      for(unsigned i=0;i<3;++i)ck(158,states[i]==(i==expected?slotHeld:before[i]));
    }while(std::next_permutation(order.begin(),order.end()));
  }
  // Release matches exact generation and held state; stale duplicate release is inert.
  for(unsigned state=0;state<4;++state)for(unsigned slot=0;slot<5;++slot)
  for(unsigned version:{1u,kSm8750CameraLiveVersion,99u})for(uint64_t seq:{99ull,100ull,101ull}){
    LiveSlotState slots[3]{slotFree,LiveSlotState(state),slotReady};Sm8750CameraLiveFrame frames[3]{};frames[1].sequence=100;
    bool exp=slot==1&&state==slotHeld&&version==kSm8750CameraLiveVersion&&seq==100;
    Sm8750CameraLiveReleaseArgs a{version,slot,seq};
    ck(159,releaseLease(slots,frames,a)==exp&&slots[1]==(exp?slotFree:LiveSlotState(state)));
    ck(159,!releaseLease(slots,frames,a)&&slots[0]==slotFree&&slots[2]==slotReady);
  }
  // Even-aligned aspect crop; compare independent brute-force closest contained crop with one full dimension.
  for(unsigned sw:{8u,12u,40u,64u,2104u})for(unsigned sh:{8u,12u,30u,60u})
  for(unsigned dw:{4u,8u,16u,30u,64u})for(unsigned dh:{4u,8u,18u,48u}){
    unsigned x,y,w,h;ck(160,!erhaiIspCropRect(sw,sh,dw,dh,&x,&y,&w,&h));
    unsigned ew=sw,eh=sh;
    if(uint64_t(sw)*dh>uint64_t(sh)*dw){ew=8;for(unsigned a=8;a<=sw;a+=2)if(uint64_t(a)*dh<=uint64_t(sh)*dw)ew=a;}
    if(uint64_t(sw)*dh<uint64_t(sh)*dw){eh=8;for(unsigned a=8;a<=sh;a+=2)if(uint64_t(a)*dw<=uint64_t(sw)*dh)eh=a;}
    ck(160,w==ew&&h==eh&&x==((sw-ew)/4)*2&&y==((sh-eh)/4)*2);
  }
  // Row-slice unpack with padding and rotation; ensure the other rows and tail remain unmodified.
  for(unsigned w:{8u,12u,20u,64u})for(unsigned h:{8u,18u})for(unsigned pad:{1u,17u})
  for(unsigned rot:{0u,1u})for(unsigned black:{0u,64u,512u,1022u}){
    unsigned stride=w*5/4+pad;std::vector<uint8_t> raw(stride*h,0x37);std::vector<uint16_t> image(w*h+7,0xcafe);
    auto val=[](unsigned x,unsigned y){return (x*97+y*157+19)%1024;};
    for(unsigned y=0;y<h;++y)for(unsigned x=0;x<w;x+=4){
      auto q=&raw[y*stride+(x/4)*5];q[4]=0;
      for(unsigned i=0;i<4;++i){unsigned v=val(x+i,y);q[i]=v>>2;q[4]|=(v&3)<<(i*2);}
    }
    ErhaiIspUnpackJob j{raw.data(),image.data(),w,h,stride,black,int(rot),1};
    erhaiIspUnpackRows(&j,2,h-2);
    for(unsigned y=0;y<h;++y)for(unsigned x=0;x<w;++x){
      unsigned v=val(rot?w-1-x:x,rot?h-1-y:y);
      ck(161,image[y*w+x]==(y<2||y>=h-2?0xcafe:v>black?v-black:0));
    }
    ck(161,std::all_of(image.end()-7,image.end(),[](uint16_t v){return v==0xcafe;}));
  }
  // Denoise history belongs to geometry, not allocation size or capacity.
  for(unsigned w:{8u,16u,40u})for(unsigned h:{8u,12u,18u}){
    ErhaiIspDenoiseBuf d{};
    ck(162,!erhaiIspDenoiseEnsure(&d,w,h));d.prevValid=1;
    auto a=d.tmpY,b=d.prevY,c=d.tmpUV,e=d.prevUV;
    ck(162,!erhaiIspDenoiseEnsure(&d,w,h)&&d.prevValid==1&&a==d.tmpY&&b==d.prevY&&c==d.tmpUV&&e==d.prevUV);
    ck(162,erhaiIspDenoiseEnsure(&d,w+1,h)==-1&&d.prevValid==1&&d.prevW==w&&d.prevH==h);
    ck(162,!erhaiIspDenoiseEnsure(&d,h,w)&&d.prevValid==(h==w)&&a==d.tmpY&&b==d.prevY);
    erhaiIspDenoiseReset(&d);
    ck(162,!d.prevValid&&!d.prevW&&!d.prevH&&d.tmpY==a&&d.capY>=w*h);
    erhaiIspDenoiseFree(&d);erhaiIspDenoiseFree(&d);
    ck(162,!d.prevValid&&!d.tmpY&&!d.prevUV&&!d.capY&&!d.capUV);
  }
  // Concurrent first access of LUT; compare every byte with independently generated single-thread reference.
  std::barrier sync(8);std::array<std::array<uint8_t,4096>,8> copies{};
  std::vector<std::thread> th;
  for(unsigned i=0;i<8;++i)th.emplace_back([&,i]{sync.arrive_and_wait();auto p=erhaiIspToneLut4096();std::copy(p,p+4096,copies[i].begin());});
  for(auto& t:th)t.join();
  for(unsigned i=0;i<4096;++i){
    double hr=double(float(1.36)),x=hr*i/4095.0;x=x<=.003?0:(x-.003)/.997;x=std::min(hr,x);
    double t=x;
    if(x>.72){double z=(x-.72)/(hr-.72),q=1-z;
      // Hermite interpolation between knee & shoulder, tangent slopes 1 and 0.
      t=(1+2*z)*q*q*.72+z*q*q*(hr-.72)+z*z*(3-2*z);
    }
    t=std::clamp(t,0.0,1.0);double s=t<=.0031308?t*12.92:1.055*std::pow(t,1.0/2.4)-.055;
    auto ref=std::llround(255*(.9*s+.1*s*s*(3-2*s)));
    for(auto& c:copies)ck(163,std::abs(int(c[i])-int(ref))<=1&&c[i]==copies[0][i]);
  }
}
using namespace sm8750video;
void video(){
  // Plane extent no wrap and exact end, independent wide-integer arithmetic.
  for(uint64_t offset:{0ull,1ull,4096ull,UINT64_MAX-64ull})for(uint64_t stride:{0ull,1ull,16ull,1024ull,(unsigned long long)UINT64_MAX})
  for(uint64_t rows:{0ull,1ull,2ull,1024ull,(unsigned long long)UINT64_MAX})for(uint64_t width:{0ull,1ull,15ull,1024ull})for(uint64_t size:{0ull,4096ull,(unsigned long long)UINT64_MAX}){
    // product fits unsigned __int128 since rows-1 < UINT64_MAX and width/offset sum max 2^65-2.
    bool expected=rows&&width&&stride>=width&&(__uint128_t(offset)+__uint128_t(rows-1)*stride+width<=size);
    ck(164,vtcontract::extent(offset,stride,rows,width,size)==expected);
  }
  // Full frame surface format, linearity and overlap rejection at exact last active row.
  for(unsigned depth:{8u,10u})for(unsigned w:{320u,640u})for(unsigned extra:{0u,16u,128u})for(unsigned mode=0;mode<7;++mode){
    auto fmt=vtwire::cc(depth==10?"x420":"420v");unsigned b=depth==10?2:1,h=240,stride=(w+extra)*b;
    uint64_t active=uint64_t(h-1)*stride+w*b,off=active;
    vtcontract::Surface s{};s.id=1;s.format=fmt;s.planes=2;s.plane[0]={w+extra,h,0,stride,0};s.plane[1]={(w+extra)/2,h/2,off,stride,0};
    s.size=off+uint64_t(h/2-1)*stride+w*b;
    if(mode==1)--s.size;if(mode==2)s.plane[1].offset-=b;if(mode==3)s.plane[0].nonlinear=1;if(mode==4)s.planes=1;
    if(mode==5)s.plane[1].width+=1;if(mode==6)s.format=vtwire::cc(depth==10?"420v":"x420");
    ck(165,vtcontract::surface(s,w,h,fmt)==(mode==0));
  }
  // Odd-size tile crops retain ceil-half chroma, while origins must be even.
  for(unsigned depth:{8u,10u})for(unsigned x:{0u,2u,3u,316u})for(unsigned y:{0u,2u,235u,236u})
  for(unsigned w:{1u,2u,3u,4u,5u})for(unsigned h:{1u,2u,3u,4u,5u}){
    auto fmt=vtwire::cc(depth==10?"x420":"420v");unsigned b=depth==10?2:1;
    vtcontract::Surface s{};s.format=fmt;s.planes=2;s.plane[0]={320,240,0,320*b,0};s.plane[1]={160,120,320*240*b,320*b,0};s.size=320*360*b;
    auto at=vtcontract::Placement{x,y,w,h,x,y};bool valid=x%2==0&&y%2==0&&x+w<=320&&y+h<=240;
    ck(166,vtcontract::placement(s,fmt,320,240,at)==valid);
  }
  // Real segmented copy with arbitrary byte partitioning and partial failure.
  for(unsigned depth:{8u,10u})for(unsigned tile:{0u,1u})for(unsigned chunk:{7u,257u,1024u,65536u}){
    unsigned b=depth==10?2:1;
    native::Layout l{}; l.bitdepth=depth;l.codec=vtwire::cc(depth==10?"hvc1":"avc1");l.format=vtwire::cc(depth==10?"x420":"420v");
    l.stride=((l.width*b+(depth==10?255:127))&~(depth==10?255:127));l.uvOffset=l.stride*l.scanlines;l.bytes=l.uvOffset+l.stride*128;
    std::vector<uint8_t> src(l.bytes);for(unsigned i=0;i<src.size();++i)src[i]=(i*91+17)%251;
    vtcontract::Surface s{};s.format=l.format;s.planes=2;s.plane[0]={320,240,64,320*b+16,0};
    uint64_t off=64+240*s.plane[0].stride+64;s.plane[1]={160,120,off,320*b+16,0};s.size=off+120*s.plane[1].stride+64;
    auto at=tile?vtcontract::Placement{2,4,17,19,14,6}:vtcontract::Placement{0,0,320,240,0,0};
    std::vector<uint8_t> expected(s.size,0xcd);
    for(unsigned p=0;p<2;++p)for(unsigned y=0;y<(p?(at.height+1)/2:at.height);++y){
      auto source=(p?l.uvOffset:0)+(at.y/(p?2:1)+y)*l.stride+at.x*b;
      auto dest=s.plane[p].offset+(at.dy/(p?2:1)+y)*s.plane[p].stride+at.dx*b;
      auto bytes=(p?((at.width+1)/2)*2:at.width)*b;
      std::copy_n(src.begin()+source,bytes,expected.begin()+dest);
    }
    struct Publisher {
      unsigned finishCount=0;uint8_t* base;std::vector<bool> cleanBytes;bool range=true;
      void clean(uint8_t *p,uint64_t n){size_t pos=p-base;if(pos+n>cleanBytes.size()){range=false;return;}for(size_t i=pos;i<pos+n;++i)cleanBytes[i]=true;}
      void finish(){++finishCount;}
    };
    unsigned maxCalls=0; for(unsigned choice=0;choice<4;++choice){unsigned failure=choice==0?0:choice==1?1:choice==2?std::max(1u,maxCalls/2):maxCalls;
      std::vector<uint8_t> dest(s.size,0xcd); unsigned calls=0;
      Publisher pub{0,dest.data(),std::vector<bool>(dest.size())};
      auto window=[&](uint64_t pos,uint8_t *&addr,uint64_t &len){
        ++calls;if(failure&&calls==failure)return false;
        addr=dest.data()+pos;len=std::min<uint64_t>(chunk-(pos%chunk),dest.size()-pos);return true;
      };
      bool ok=tile?vtsurface::copyTileAndPublishSegments(l,src.size(),src.data(),s,at,window,pub):
                   vtsurface::copyAndPublishSegments(l,src.size(),src.data(),s,window,pub);
      if(!failure){maxCalls=calls;ck(167,ok&&dest==expected&&pub.finishCount==1&&pub.range);
        for(size_t i=0;i<dest.size();++i)if(expected[i]!=0xcd)ck(167,pub.cleanBytes[i]);
      }else{
        ck(168,!ok&&calls==failure&&pub.finishCount==0&&pub.range);
        // No modification outside the intended samples, even before a failed window.
        for(size_t i=0;i<dest.size();++i)ck(168,dest[i]==0xcd||dest[i]==expected[i]);
      }
    }
  }
  // Completion flags represent only async & dropped image, not arbitrary caller bitfields.
  for(unsigned flag=0;flag<256;++flag)for(bool image:{false,true})for(int e:{-1,0,1,27}){
    unsigned exp=(flag%2)+((!image||e!=0)?2:0);
    ck(169,vtcontract::completionInfo(flag,image,e)==exp);
  }
  // Invalid surface must be rejected before copying or publishing any bytes.
  for(unsigned which=0;which<7;++which){
    native::Layout l{};vtcontract::Surface s{};s.format=l.format;s.planes=2;s.size=320*360;
    s.plane[0]={320,240,0,320,0};s.plane[1]={160,120,320*240,320,0};std::vector<uint8_t> src(l.bytes,0),dst(s.size,0xad);
    if(which==0)l.bytes=l.uvOffset;if(which==1)l.uvOffset=0;if(which==2)s.format=vtwire::cc("x420");
    if(which==3)s.planes=1;if(which==4)s.plane[0].stride=319;if(which==5)s.plane[1].nonlinear=1;
    if(which==6)s.size=32;
    unsigned calls=0;struct Pub{unsigned n=0;void clean(uint8_t*,uint64_t){++n;}void finish(){++n;}}pub;
    auto window=[&](uint64_t p,uint8_t *&ptr,uint64_t &len){++calls;ptr=dst.data()+p;len=dst.size()-p;return true;};
    ck(170,!vtsurface::copyAndPublishSegments(l,src.size(),src.data(),s,window,pub)&&!calls&&!pub.n&&std::all_of(dst.begin(),dst.end(),[](uint8_t x){return x==0xad;}));
  }
}
int main(){
  focus();camera();video();
  for(unsigned i=151;i<=170;++i)std::cout<<"ROUND "<<i<<" "<<n[i]<<" "<<bad[i]<<"\n";
  return std::accumulate(bad,bad+171,0u)!=0;
}
