// SPDX-License-Identifier: BSD-2-Clause-Patent
// Same actual generated worker and FC register model as TM03. Use an independent
// floating-point oracle only in this host test; the driver remains fixed point.
#define Y700_COLOR_WORKER_FIXTURE_ONLY
#include "../test_color.cpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
using namespace pcc;
namespace {
using Row=std::array<int32_t,3>;
unsigned checks, missed, workerCases;
void expect(bool ok) { ++checks; if (!ok) ++missed; }
long roundAway(double x) { return std::lround(x); }
// Exact *model* contract: 257 nearest Q16 nodes of gamma 2.2 and linearly
// interpolated in between. Also test against continuous pow above the toe.
int gain(int sum) {
    if(sum<=0 || sum>=kOne) return sum;
    const int i=sum/256, f=sum%256;
    auto node=[](int x){return roundAway(kOne*std::pow(x/256.0,1.0/2.2));};
    return int(roundAway((node(i)*(256-f)+node(i+1)*f)/256.0));
}
Row encoded(Row r) {
    const int sum=r[0]+r[1]+r[2];
    if (sum>0) for (int &q:r) q=int(roundAway(double(q)*gain(sum)/sum));
    return r;
}
uint32_t word(int q) {return uint32_t(std::clamp<long>(roundAway(q/2.0),-0x20000,0x1ffff))&0x3ffff;}
std::array<uint64_t,9> raw(Matrix m) {
    std::array<uint64_t,9> words{};
    for(unsigned o=0;o<3;++o)for(unsigned i=0;i<3;++i)
        words[3*o+i]=uint64_t(int64_t(m.m[o][i])*65536);
    return words;
}
void set(const Matrix &m) {
    auto a=raw(m);
    expect(gS.nightShift.setMatrix(a.data())==NightShift::Input::accepted);
}
void run(const Matrix &m, int correction) {
    set(m);
    gS.nightShift.setCorrection(correction);
    nightShiftUpdateLocked(false,"host");
    for(unsigned d=0;d<2;++d) for(unsigned o=0;o<3;++o) {
        const Row r=encoded({m.m[o][0],m.m[o][1],m.m[o][2]});
        for(unsigned i=0;i<3;++i) {
            // The second half has its own encoded-space calibration: 0.5 red
            // and 0.75 green; applying gamma to those again is observably wrong.
            const double base=(d==1 && o==0) ? .5 : (d==1 && o==1) ? .75 : 1.0;
            const int q=int(roundAway(roundAway(base*r[i])*double(correction)/kOne));
            expect(gIo.pccActive[d][kPccCoef[o][i]/4]==word(q));
        }
    }
    ++workerCases;
}
}
int main() {
    // Compare every reducible Q16 input: pure diagonal and signed mixtures,
    // including both below and above the first LUT interval.
    NightShift state;
    for(int w=1;w<kOne;++w) {
        Matrix a={{{w,0,0},{kOne/4,w-kOne/4,0},{-kOne/8,kOne/4,w-kOne/8}}};
        auto s=raw(a);
        expect(state.setMatrix(s.data())==NightShift::Input::accepted);
        const auto c=state.corrected();
        for(unsigned o=0;o<3;++o) {
            const Row r=encoded({a.m[o][0],a.m[o][1],a.m[o][2]});
            for(unsigned i=0;i<3;++i) expect(c.m[o][i]==std::clamp(r[i],-4*kOne,4*kOne));
        }
        if (w>=kOne/32) expect(std::abs(c.m[0][0]/double(kOne)-std::pow(w/double(kOne),1/2.2))<0.00019);
    }
    expect(!notify(true));
    gA.nightShift=true;
    // Seed DSPP1 only. DSPP0 is initially bypassed. Exact restore must
    // retain both the enable words and distinct factory coefficients.
    gIo.pccActive[1][0]=gIo.pccShadow[1][0]=1;
    for(unsigned i=0;i<3;++i)
        gIo.pccActive[1][kPccCoef[i][i]/4]=gIo.pccShadow[1][kPccCoef[i][i]/4]=i==0?0x4000:i==1?0x6000:0x8000;
    expect(capturePanelPcc(gIo,readPath(gIo),gNightShiftBase));
    gNightShiftLast=gNightShiftBase;
    const auto first=diagonal(kOne,3*kOne/4,kOne/2);
    run(first,kOne);
    const unsigned halfBlue=gIo.pccActive[0][kPccCoef[2][2]/4];
    for (int i=0;i<=64;++i) {
        Matrix mix={{{kOne/2,kOne/8,0},{-kOne/8,kOne/2+i*256,kOne/8},{0,kOne/8,kOne/4+i*256}}};
        run(mix,kOne); run(mix,3*kOne/4);
    }
    // Positive gains >= unity, zero and negative row sums stay as sent.
    run(Matrix{{{kOne,kOne/8,-kOne/8},{-kOne/8,kOne/8,0},{-kOne/4,kOne/8,0}}},kOne);
    run(Matrix{{{kOne,kOne/8,kOne/8},{0,kOne,0},{0,0,kOne/2}}},kOne);
    const auto last=gNightShiftLast;
    uint64_t blank[9]={}; expect(gS.nightShift.setMatrix(blank)==NightShift::Input::blank);
    blank[0]=5ull<<32; expect(gS.nightShift.setMatrix(blank)==NightShift::Input::invalid);
    nightShiftUpdateLocked(false,"invalid");expect(same(last,gNightShiftLast));
    power(false); set(first); nightShiftUpdateLocked(false,"dark");expect(same(last,gNightShiftLast));
    power(true);expect(!same(last,gNightShiftLast));
    const auto warm=gNightShiftLast;gIo.loseRead=true;set(diagonal(kOne,kOne,kOne/4));
    nightShiftUpdateLocked(false,"retry");expect(gPccFailures==1&&!gPccBroken&&same(warm,gNightShiftLast));
    set(identity());nightShiftUpdateLocked(false,"identity");
    expect(same(gNightShiftBase,gNightShiftLast));
    expect(!gIo.pccActive[0][0] && gIo.pccActive[1][0]==1);
    expect(gIo.refused.empty() && !gIo.storesTo(pccReg(2,0)) && !gIo.storesTo(pccReg(3,0)));
    std::printf("FC-PCC: %u checks, %u mismatches, %u two-half worker cases, half-blue Q15=0x%04x\n",checks,missed,workerCases,halfBlue);
    return missed ? EXIT_FAILURE : EXIT_SUCCESS;
}
