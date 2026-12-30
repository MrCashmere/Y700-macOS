# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Add focused fault injection at existing FC model's flush boundary (no hardware)."""
from pathlib import Path

def prepare(original,output):
    source=Path(original).read_text()
    def once(a,b):
        nonlocal source
        if source.count(a)!=1:raise ValueError('changed FC fixture '+a[:40])
        source=source.replace(a,b)
    once('bool paused = false;','''bool paused = false;
enum class Trial { None, Transient, ClockLost, Pending, Blank, Unreadable, PriorUncertain, Persistent };
Trial trial=Trial::None;
unsigned trialFlushes=0;''')
    marker='        if (change==Change::ActiveH) regs[kDsi0Pa+kDsiActiveH]^=1;'
    once(marker,marker+'''
        if (trial!=Trial::None) {
            ++trialFlushes;
            if (trialFlushes == 1 || trial == Trial::Persistent) {
                // The first transaction completed at both link counters but
                // one timing readback differs. All other fault cases change a
                // gate only after the initial, qualified writes took place.
                regs[kDsi1Pa+kDsiTotal]^=1;
                if (trial == Trial::ClockLost) regs[kDispCcGdscPage]=0;
                if (trial == Trial::Pending) regs[kCtl0Pa+kCtlFlush]=1;
                if (trial == Trial::Blank) regs[kIntf2Pa+kIntfLineCount]=0;
                if (trial == Trial::Unreadable) regs[kDsi1Pa+kDsiTotal]=~0u;
            }
        }''')
    once('int main()', 'void existingFcRegression()')
    source+='''
int main(){
    unsigned cases=0, checks=0, mismatches=0;
    const auto check=[&](bool ok){++checks; mismatches+=!ok;};
    for(const auto &a:kModes) for(const auto &b:kModes) {
        if(a.hz==b.hz)continue;
        for(auto faultCase:{Trial::Transient,Trial::ClockLost,Trial::Pending,Trial::Blank,
                            Trial::Unreadable,Trial::PriorUncertain,Trial::Persistent}) {
            trial=Trial::None;
            setup(a);
            assert(!applyRefreshHz(a.hz));
            // Repeat both with and without a simultaneous external display vote.
            for(uint32_t dp:{0u, y700bw::scanout(3840,2250,60)}) {
                trial=Trial::None;
                setup(a);assert(!applyRefreshHz(a.hz));
                shared.dp=dp;
                const auto oldVote=shared.panel;
                const auto oldCount=published;
                const auto oldAbort=cancelled;
                if(faultCase==Trial::PriorUncertain)timingUnconfirmed=true;
                trial=faultCase;trialFlushes=0;writes=0;
                const auto result=y700_set_digital_out_mode(ctx,kColorID,b.timingId);
                ++cases;
                expectMode(a); // original public IOMFB fields and timing block, unchanged in both variants
                check(result==kIOReturnNotReady);check(gRegs.currentHz==a.hz && locks==0);
                check(shared.dp==dp && cancelled==oldAbort);
                const bool restored=faultCase==Trial::Transient;
                const bool attempted=restored || faultCase==Trial::Persistent;
                check(trialFlushes==(attempted?2u:1u));
                check(timingUnconfirmed==!restored);
                check(published==oldCount+unsigned(restored));
                if(restored){
                    check(timingMatches(a));
                    check(shared.panel==oldVote && shared.beforeMode==0);
                }else{
                    check(shared.panel==y700bw::maxRate(oldVote,y700bw::scanout(1904,b.vtotal(),b.hz)));
                    check(timingUnconfirmed);
                }
                check(!regs[kDsi0Pa+kDsiTimingDbMode] && !regs[kDsi1Pa+kDsiTimingDbMode]);
                trial=Trial::None;trialFlushes=0;
                regs[kDispCcGdscPage]=0x80000000u;
                regs[kCtl0Pa+kCtlFlush]=0;regs[kIntf2Pa+kIntfLineCount]=500;
                check(!y700_set_digital_out_mode(ctx,kColorID,b.timingId));
                check(timingMatches(b) && !timingUnconfirmed);expectMode(b);
            }
        }
    }
    std::printf("FC refresh refusal cases=%u checks=%u mismatches=%u\\n",cases,checks,mismatches);
    return mismatches?1:0;
}
'''
    Path(output).write_text(source)
