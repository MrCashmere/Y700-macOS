// SPDX-License-Identifier: GPL-2.0-only
// Host-only feasibility check. Never compiled into Dock or the DP bridge.
#define main original_dp_tests
#include "tests/dp_d0_host.cpp"
#undef main
#include "Y700Dp.h"
#include "SplitPlan.h"
#include "../../dp_audio/Display.h"
#include <cassert>
#include <fstream>

namespace {
using Bytes = std::vector<uint8_t>;
constexpr DpTiming q240{972680,2560,160,48,32,1440,50,3,5,true,false};
constexpr DpTiming q120{486330,2560,160,32,64,1440,50,3,5,true,false};
constexpr DpLink two{kDpHbr3Khz,2}, four{kDpHbr3Khz,4}, lower{kDpHbr2Khz,2};
constexpr unsigned pcmKbps=48*16*2;
constexpr uint64_t ceilDiv(uint64_t a,uint64_t b) {return (a+b-1)/b;}

// Screening estimate for 8b/10b SST. See drm_dp_bw_overhead and
// drm_dp_link_symbol_cycles. This is NOT a DSC TU/DTO register calculator.
struct Budget {
    uint64_t rawKbps, estimateKbps, symbols;
    constexpr bool fits() const {return symbols<=kDpTuMaxValidSymbols;}
};
constexpr Budget budget(DpLink link,unsigned bpp,unsigned slices=0,unsigned pixelKhz=q240.pixelKhz) {
    const auto n=slices?slices:1;
    const auto cycleBits=8u*link.lanes;
    const auto sliceCycles=ceilDiv(ceilDiv(2560,n)*bpp,cycleBits)+(slices?1:0);
    const auto bits=sliceCycles*cycleBits*n;
    // Model SSC with a 6000 ppm allowance and FEC on the DSC path.
    const auto ppm=1000000u+6000u+(slices?24016u:0u);
    const auto estimate=ceilDiv(bits*pixelKhz*ppm,2560ull*1000000)+pcmKbps;
    return {uint64_t(pixelKhz)*bpp,estimate,ceilDiv(estimate*kDpTuSize,dpLinkPayloadKbps(link))};
}
static_assert(dpLinkPayloadKbps(two)==12960000 && dpLinkPayloadKbps(four)==25920000);
static_assert(!dpStreamFits(q240,two) && dpStreamFits(q240,four) && dpStreamFits(q120,two));
static_assert(2560ull*1440*240*16 > uint64_t(dpLinkPayloadKbps(two))*1000);
static_assert(!budget(two,24).fits() && !budget(two,16).fits() && budget(two,12).fits());
static_assert(budget(two,8,4).symbols==40 && budget(two,10,4).symbols==50 &&
              budget(two,12,4).symbols==60 && budget(four,24).fits());
static_assert(budget(lower,8,4).fits() && !budget(lower,10,4).fits());

void showBudget() {
    puts("2560x1440 240 Hz / 972.68 MHz / stereo PCM 48 kHz 16 bit");
    puts("Profile         payload   raw    adjusted+PCM   slots/64   estimate");
    auto row=[](const char *name,DpLink l,unsigned bpp,unsigned n=0) {
        auto b=budget(l,bpp,n);
        printf("%-15s %6.2f %8.5f %9.6f %10u     %s\n",name,dpLinkPayloadKbps(l)/1e6,
               b.rawKbps/1e6,b.estimateKbps/1e6,unsigned(b.symbols),b.fits()?"fits":"over");
    };
    row("4xHBR3 RGB8",four,24);
    row("2xHBR3 RGB8",two,24);
    row("2xHBR3 422/8",two,16);
    row("2xHBR3 420/8",two,12);
    row("2xHBR3 DSC8",two,8,4);
    row("2xHBR3 DSC10",two,10,4);
    row("2xHBR3 DSC12",two,12,4);
    row("2xHBR2 DSC8",lower,8,4);
    puts("Rates in Gbit/s. Link budget only. No PPS/SDP scheduling, DSC encoder or live USB validation.");
}

// Use the project's existing 4-lane RGB policy ONLY to identify a permitted
// source raster. Do not add the raster to the two-lane RGB menu.
erhaidpext::Timing select240(EdidInfo info,DpLink link) {
    y700dp::filterModes(info,link);
    auto modes=buildDpExternalModes(info,link,DpPixelFormat::Rgb8);
    for (size_t i=0;i<modes.count;i++) {
        auto t=y700dp::entry(modes.modes[i],modes.timingId(i));
        y700dp::split::Scanout path{};
        if (t.width==2560 && t.height==1440 && t.refreshHz==240 && y700dp::supports(modes.modes[i])
            && path.configure(t) && path.dual) return t;
    }
    return {};
}

struct Dump {
    const Bytes &data;
    Aux auxRead(uint32_t off,uint8_t *dst,size_t n) {
        if (off>data.size() || n>data.size()-off) return Aux::ShortTransfer;
        std::copy_n(data.data()+off,n,dst);
        return Aux::Ack;
    }
};
enum class Result { candidate, missing, badEdid, timing, audio, link, fec, passthrough,
                    decoder, rgb, slices, throughput, branch };
const char *reason(Result r) {
    switch(r) {
        case Result::candidate: return "接收端通过初筛，仍需验证实际训练、源端编码、音频调度和 USB 速率";
        case Result::missing: return "DPCD 不完整或无法解析，请核对扩展接收能力块";
        case Result::badEdid: return "EDID 损坏、不完整或超出项目解析范围";
        case Result::timing: return "未找到项目支持的 2560x1440 240 Hz RGB 时序";
        case Result::audio: return "未确认 CTA 双声道 48 kHz 16 位 LPCM";
        case Result::link: return "不符合此次 DP 1.4 及以上、HBR3 至少两通道的试验目标";
        case Result::fec: return "未声明 FEC";
        case Result::passthrough: return "只声明 DSC 透传，需另查下游解码器及完整路径";
        case Result::decoder: return "未确认 DSC 1.2 解码能力";
        case Result::rgb: return "未确认 RGB 8 bpc 或所选块预测、行缓冲参数";
        case Result::slices: return "四切片未声明，或最大切片宽度字段无效";
        case Result::throughput: return "每片峰值吞吐不足或未明确报告";
        case Result::branch: return "检测到分支或转换器，需另查整条链路的解码、输出与音频转发";
    }
    return "未知";
}

Result screen(const Bytes &d,const Bytes &edid,bool verbose=false) {
    EdidInfo info{};
    if (edid.size()<128 || edid.size()!=128u*(1u+edid[126]) ||
        parseEdid(edid.data(),edid.size(),info)!=EdidStatus::Ok) return Result::badEdid;
    const auto t=select240(info,four);
    if (!t.id) return Result::timing;
    const bool pcm=y700dpa::acceptsStereo(edid.data(),edid.size());
    if (verbose) printf("EDID %.3f MHz, LPCM %s, DSC8 estimate %.6f Gbit/s\n",
        t.pixelHz/1e6,pcm?"yes":"no",budget(two,8,4,t.pixelHz/1000).estimateKbps/1e6);
    if (!pcm) return Result::audio;
    DpReceiverCaps caps{};
    Dump dump{d}; Aux status{};
    if (d.size()<0x91 || !dp_train_detail::readReceiverCaps(dump,caps,status) ||
        d[0x60]==255 || d[0x90]==255) return Result::missing;
    // DisplayPort DPCD, not eDP/HDMI DSC fields. Conservative 4x640
    // profile, RGB8 with block prediction and a 9-bit line buffer.
    unsigned code=d[0x6b]&15;
    unsigned peak=code==0?0:code==15?170:code==1?340:400+50*(code-2);
    unsigned width=d[0x6c]*320u;
    if (verbose) printf("DPCD rev=%02x max=%u Mbit/s x%u DSC=%02x rev=%02x FEC=%02x "
                        "slice_caps=%02x width=%u peak=%u MPixel/s\n",
        caps.revision,caps.maxRateKhz/100,caps.maxLanes,d[0x60],d[0x61],d[0x90],d[0x64],width,peak);
    if (caps.revision<0x14 || caps.maxRateKhz<two.rateKhz || caps.maxLanes<2) return Result::link;
    if (!(d[0x90]&1)) return Result::fec;
    if (!(d[0x60]&1)) return d[0x60]&2 ? Result::passthrough : Result::decoder;
    if (d[0x61]!=0x21) return Result::decoder;
    if (!(d[0x69]&1) || !(d[0x6a]&2) || !(d[0x66]&1) || (d[0x65]&15)>7) return Result::rgb;
    // The declared maximum has a 2560 px minimum (drm_dp.h). The
    // selected width itself is 640 px, not 2560 px.
    if (!(d[0x64]&8) || width<2560 || d[0x6c]==255) return Result::slices;
    if (uint64_t(peak)*4000000<t.pixelHz) return Result::throughput;
    if (caps.downstream!=DpDownstreamPort::None) return Result::branch;
    return Result::candidate;
}

// Simulate the stock stream-0 LINK window. Sentinel values are not PPS
// payloads. No register or packet programming on any device.
struct Ram {
    std::array<uint32_t,kDpLinkBytes/4> words{};
    bool current(const y700dpa::Link &) {return true;}
    bool accessible(const y700dpa::Link &) {return true;}
    uint32_t rd(uint64_t addr) {
        assert(addr>=kDpLink && addr<kDpLink+kDpLinkBytes && !(addr&3));
        return words[(addr-kDpLink)/4];
    }
    void wr(uint64_t addr,uint32_t value) {
        auto off=addr-kDpLink;
        assert(off==kLinkLevels || (off>=0x200 && off<=0x2ac && !(off&3)));
        words[off/4]=value;
    }
    bool markPps(unsigned bytes,uint32_t tag) {
        if (bytes!=88 || 0x1a8+bytes>0x200) return false;
        for (unsigned i=0;i<bytes/4;i++) words[0x1a8/4+i]=tag+i;
        return true;
    }
};
void audioBoundary() {
    static_assert(0x1a8+22*4==0x200 && 0x1a8+32*4>0x210);
    Ram ram;
    ram.words[kLinkMainlinkCtrl/4]=1;
    ram.words[kLinkMainlinkReady/4]=1;
    ram.words[kLinkConfigCtrl/4]=1u<<4;
    ram.words[kLinkLevels/4]=0xa05;
    ram.words[0x228/4]=1u<<17;
    ram.words[0x22c/4]=0x103;
    for (unsigned off=0x180;off<0x200;off+=4) ram.words[off/4]=off;
    assert(ram.markPps(88,0x1000));
    const auto before=ram.words;
    y700dpa::Link link{two,1,1,true,true,true};
    y700dpa::Display<Ram> audio(ram);
    assert(audio.start(link) && audio.streaming(link));
    assert(std::equal(before.begin()+0x180/4,before.begin()+0x200/4,ram.words.begin()+0x180/4));
    auto playing=ram.words;
    assert(!ram.markPps(128,0x2000) && ram.words==playing);
    assert(ram.markPps(88,0x3000) && audio.streaming(link));
    assert(std::equal(playing.begin()+0x200/4,playing.end(),ram.words.begin()+0x200/4));
    auto expected=before;
    std::copy_n(ram.words.begin()+0x1a8/4,22,expected.begin()+0x1a8/4);
    assert(audio.restore(link) && ram.words==expected);
    puts("PASS DP audio start, 88-byte PPS window refresh and audio restore; 128-byte copy rejected by model");
}
void test() {
    audioBoundary();
    for (unsigned p:{3u,4u,5u,6u}) {
        auto pin=pinInfo(p);
        assert(pin.supported && pin.usb3==(p==4 || p==6));
        assert(pin.lanes==(pin.usb3?2:4));
    }
    auto detail=displayIdTimingBlock(true);
    constexpr auto k=q240.pixelKhz-1;
    detail[8]=uint8_t(k); detail[9]=uint8_t(k>>8); detail[10]=uint8_t(k>>16);
    detail[22]=49;
    sealDisplayId(detail);
    Block cta{2,3,8,0,0x23,9,4,1};
    seal(cta.data());
    auto edid=wireEdid({baseBlock(k1080p60,2),cta,detail});
    EdidInfo info{};
    assert(parseEdid(edid.data(),edid.size(),info)==EdidStatus::Ok);
    auto timing=select240(info,four);
    assert(timing.pixelHz==972680000 && erhaidpext::busTiming(timing).pixelHz==486340000);
    assert(!select240(info,two).id);
    assert(buildDpExternalModes(info,two,DpPixelFormat::Ycbcr420).count==0);
    Bytes d(0x91);
    d[0]=0x14; d[1]=0x1e; d[2]=0xc4; d[3]=0x80; d[6]=1;
    d[0x60]=1; d[0x61]=0x21; d[0x64]=8; d[0x66]=1;
    d[0x69]=1; d[0x6a]=2; d[0x6b]=1; d[0x6c]=8; d[0x90]=1;
    assert(screen(d,edid)==Result::candidate);
    auto change=[&](unsigned i,uint8_t v,Result expected) {
        auto altered=d; altered[i]=v;
        assert(screen(altered,edid)==expected);
    };
    change(1,0x14,Result::link); change(2,1,Result::link);
    change(5,1,Result::branch); change(14,128,Result::missing);
    change(0x60,2,Result::passthrough); change(0x60,0,Result::decoder);
    change(0x61,0x11,Result::decoder); change(0x90,0,Result::fec);
    change(0x69,2,Result::rgb); change(0x6a,4,Result::rgb);
    change(0x65,8,Result::rgb); change(0x66,0,Result::rgb);
    change(0x64,2,Result::slices); change(0x6c,2,Result::slices);
    change(0x6b,15,Result::throughput); change(0x6b,0,Result::throughput);
    for (size_t i=0;i<d.size();i++) assert(screen(Bytes(d.begin(),d.begin()+i),edid)==Result::missing);
    auto ext=d;
    ext.resize(0x2210);
    std::copy_n(d.begin(),16,ext.begin()+0x2200);
    ext[14]=128; ext[0]=0x12;
    assert(screen(ext,edid)==Result::candidate);
    assert(screen(d,wireEdid({baseBlock(k1080p60,1),cta}))==Result::timing);
    assert(screen(d,wireEdid({baseBlock(k1080p60,1),detail}))==Result::audio);
    edid[127]^=1;
    assert(screen(d,edid)==Result::badEdid && !failures);
    puts("PASS synthetic EDID/DPCD, extended caps, partial reads, RGB mode limits and D/F vs C/E");
}
Bytes readFile(const char *path,size_t limit) {
    std::ifstream input(path,std::ios::binary|std::ios::ate);
    auto n=input.tellg();
    if (n<=0 || uint64_t(n)>limit) return {};
    Bytes b(static_cast<size_t>(n));
    input.seekg(0);
    if (!input.read(reinterpret_cast<char *>(b.data()),n)) return {};
    return b;
}
} // namespace
int main(int argc,char **argv) {
    if (argc==1) {test(); showBudget(); return 0;}
    if (argc!=3) {puts("usage: bash check.sh [dpcd.bin edid.bin]"); return 2;}
    auto d=readFile(argv[1],1u<<20), e=readFile(argv[2],kEdidMaxBytes);
    if (d.empty() || e.empty()) {puts("输入为空、不可读或文件过大");return 2;}
    auto r=screen(d,e,true);
    puts(reason(r));
    return r==Result::candidate ? 0 : 1;
}
