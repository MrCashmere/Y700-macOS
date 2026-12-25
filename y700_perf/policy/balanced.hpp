// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdint>

using Caps = std::array<int,3>;  // Perf kHz, Prime kHz, Adreno MHz
enum Level { Interactive, Sustained, Background, Still, Warm, Hot, LongCpu, LongGpu, LongBoth };
constexpr const char *names[] = {"interactive","sustained","background","still","warm","hot","long-cpu","long-gpu","long-both"};
constexpr Caps limits[] = {
    {3072000,3801600,900}, {2745600,3072000,734}, {2400000,2649600,525},
    {1555200,1689600,342}, {2400000,2246400,525}, {1785600,1958400,342},
    {2400000,2649600,734}, {2745600,3072000,660}, {2400000,2649600,660}
};
// One sample each second under load. Only distinct, consistent discharge
// readings count. ErhaiPower refreshes every 5 s on battery. Keep the ordinary governor if telemetry is unavailable.
struct PowerGate {
    int64_t cycles=-1, errors=-1, timeouts=-1, ucsi=-1;
    unsigned high=0,low=0;
    double stamp=-1;
    bool engaged=false;
    template<class Sample> bool update(const Sample &s,double now) {
        if (!s.clean || !std::isfinite(s.load) || s.load<=0 || !std::isfinite(now)) {
            *this={};return false;
        }
        if (stamp>=0 && (s.cycles<cycles || s.errors!=errors || s.timeouts!=timeouts ||
            s.ucsi!=ucsi || now<stamp || now-stamp>8.0)) {
            *this={};return false;
        }
        if (cycles==s.cycles) return engaged;
        bool first=stamp<0;
        cycles=s.cycles;errors=s.errors;timeouts=s.timeouts;ucsi=s.ucsi;stamp=now;
        if (first) return false;
        high=s.load>=18000 ? std::min(3u,high+1) : 0;
        low=s.load<=15000 ? std::min(2u,low+1) : 0;
        if (high>=3) engaged=true;
        if (low>=2) engaged=false;
        return engaged;
    }
};
struct Reading {
    double cpu=-1, gpu=-1, idle=-1, cpuC=-1, gpuC=-1, skin=-1;
    bool elevated=false;
};
struct State {
    int heat=0, cool=0, heavy=0, light=0, quiet=0;
    bool sustained=false;
    // One update per second. Only constrain the saturated domain, after a
    // long run at elevated power. New input after inactivity restarts the hold.
    struct LoadHold {
        int high=0,low=0;
        bool on=false;
        bool update(double pct,bool eligible) {
            if (!eligible) { *this={}; return false; }
            high=pct>=80 ? std::min(12,high+1) : 0;
            low=pct<62 ? std::min(3,low+1) : 0;
            if(high==12) on=true;
            if(low==3) on=false;
            return on;
        }
    } cpuHold,gpuHold;
    void resetHolds(){cpuHold={};gpuHold={};}
    bool previousInput=false;
    Level level=Interactive;
    Caps step(const Reading &s, Caps original) {
        // No input alone does not establish idleness (playback, compilation).
        bool valid=s.cpu>=0 && s.gpu>=0;
        bool busy=s.cpu>=45 || s.gpu>=50;
        heavy=busy ? std::min(heavy+1,4) : 0;
        light=valid && s.cpu<32 && s.gpu<35 ? std::min(light+1,5) : 0;
        if (heavy>=4) sustained=true;
        if (light>=5) sustained=false;
        bool still=valid && s.idle>=12 && s.cpu<15 && s.gpu<10;
        quiet=still ? std::min(quiet+1,4) : 0;
        // Exit immediately on input, but allow small periodic compositor bursts.
        if (quiet>=4 || (level==Still && valid && s.idle>=12 && s.cpu<23 && s.gpu<18))
            level=Still;
        else if (sustained) level=Sustained;
        else if (valid && !busy && s.idle>=12) level=Background;
        else level=Interactive;

        const bool eligible=valid && s.cpu<=100 && s.gpu<=100 && s.idle>=0 && std::isfinite(s.idle);
        const bool activeInput=s.idle>=0 && s.idle<2;
        if(activeInput && !previousInput)resetHolds();
        previousInput=activeInput;
        const bool cpuLong=cpuHold.update(s.cpu,eligible);
        const bool gpuLong=gpuHold.update(s.gpu,eligible);
        if(level==Sustained && s.elevated && (cpuLong || gpuLong))
            level=cpuLong ? (gpuLong ? LongBoth : LongCpu) : LongGpu;

        int want=s.cpuC>=95 || s.gpuC>=90 || s.skin>=49 ? 2 :
                 s.cpuC>=85 || s.gpuC>=80 || s.skin>=44 ? 1 : 0;
        if (want>=heat) { heat=want; cool=0; }
        else {
            const bool below=heat==2 ? s.cpuC<89 && s.gpuC<84 && s.skin<46 :
                                        s.cpuC<78 && s.gpuC<74 && s.skin<41;
            cool=below ? cool+1 : 0;
            if (cool>=10) { --heat; cool=0; }
        }
        Caps c=limits[level];
        if(activeInput && (level==LongBoth || level==LongCpu)) {
            c[0]=limits[Sustained][0];
            c[1]=2841600;
        }
        for (size_t i=0;i<c.size();++i) {
            if (heat) c[i]=std::min(c[i],limits[heat==2 ? Hot : Warm][i]);
            if (original[i]) c[i]=std::min(c[i],original[i]);
        }
        return c;
    }
};

// Only restore controls that we still own. User changes during a run take precedence.
template<class Backend> struct Controller {
    Backend &io;
    Caps initial{}, last{};
    std::array<bool,3> changed{};
    explicit Controller(Backend &b):io(b){}
    bool start() {
        for (int i=0;i<3;i++)
            if (!io.get(i,initial[i]) || initial[i]<0) return false;
        last=initial;
        return true;
    }
    bool apply(Caps c) {
        for (int i=0;i<3;i++) {
            int v;
            if (!io.get(i,v) || v!=last[i]) return false;
            if (c[i]==v) continue;
            if (c[i]<=0 || (initial[i] && c[i]>initial[i]) || !io.put(i,c[i])) return false;
            last[i]=c[i]; changed[i]=true;
            if (!io.get(i,v) || v!=last[i]) return false;
        }
        return true;
    }
    bool restore() {
        bool ok=true;
        for (int i=2;i>=0;--i) if (changed[i]) {
            int v;
            if (!io.get(i,v)) { ok=false; continue; }
            if (v!=last[i]) { changed[i]=false; ok=false; continue; }
            if (!io.put(i,initial[i]) || !io.get(i,v) || v!=initial[i]) { ok=false; continue; }
            last[i]=v; changed[i]=false;
        }
        return ok;
    }
};
