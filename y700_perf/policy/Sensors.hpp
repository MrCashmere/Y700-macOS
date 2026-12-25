// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "performance.hpp"
#include <cerrno>
#include <fcntl.h>
#include <CoreFoundation/CoreFoundation.h>
#include <IOKit/IOKitLib.h>
#include <mach/mach.h>
#include <sys/sysctl.h>
#include <sys/file.h>
#include <unistd.h>
#include <csignal>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <vector>
#include <string_view>

static volatile sig_atomic_t stop=0;
static void interrupt(int) { stop=1; }
static double now(){return clock_gettime_nsec_np(CLOCK_MONOTONIC_RAW)*1e-9;}
static bool readInt(const char *key,int &v){
    size_t n=sizeof v;
    return sysctlbyname(key,&v,&n,nullptr,0)==0 && n==sizeof v;
}
struct Sys {
    const char *key[3]={"kern.erhai_cpu.cap0_khz","kern.erhai_cpu.cap1_khz","machdep.sm8750_gpu_max_mhz"};
    bool get(int i,int &v){return readInt(key[i],v);}
    bool put(int i,int v){
        if(sysctlbyname(key[i],nullptr,nullptr,&v,sizeof v)){perror(key[i]);return false;}
        return true;
    }
};
static bool governor(){
    int m,a;
    return readInt("kern.erhai_cpu.mode",m) && m==2 &&
           readInt("kern.erhai_cpu.all_clusters",a) && a==0;
}
static int litProfile(){
    char buf[2048]={};size_t n=sizeof(buf)-1;
    if(sysctlbyname("machdep.sm8750_policy",buf,&n,nullptr,0))return -1;
    if(strstr(buf,"; display on; Low Power Mode 0;"))return 0;
    if(strstr(buf,"; display on; Low Power Mode 1;"))return 1;
    return -1;
}
static bool hasArg(std::string_view args,std::string_view token){
    size_t p=0;
    while((p=args.find_first_not_of(" \t\r\n",p))!=args.npos){
        auto end=args.find_first_of(" \t\r\n",p);
        if(args.substr(p,end-p)==token)return true;
        if(end==args.npos)break;
        p=end;
    }
    return false;
}
static bool board(){
    char args[4096]={}; size_t n=sizeof(args)-1;
    int max;
    if(sysctlbyname("kern.erhai_bootargs",args,&n,nullptr,0) || !governor() ||
       !readInt("machdep.sm8750_gpu_max_available_mhz",max) || max!=1100) return false;
    return hasArg(args,"y7bl=2") && hasArg(args,"sm8750-policy=2") && hasArg(args,"sm8750-gpu-idle=2");
}
static io_service_t match(const char *name){
    return IOServiceGetMatchingService(kIOMainPortDefault,IOServiceMatching(name));
}
struct Props {
    CFMutableDictionaryRef p=nullptr;
    explicit Props(io_service_t svc){
        if(svc) IORegistryEntryCreateCFProperties(svc,&p,kCFAllocatorDefault,0);
    }
    ~Props(){if(p) CFRelease(p);}
};
static constexpr int64_t missing=INT64_MIN;
static int64_t value(CFTypeRef v){
    int64_t out=missing;
    if(v && CFGetTypeID(v)==CFBooleanGetTypeID())return CFBooleanGetValue((CFBooleanRef)v);
    if(v && CFGetTypeID(v)==CFNumberGetTypeID() && CFNumberGetValue((CFNumberRef)v,kCFNumberSInt64Type,&out))return out;
    return missing;
}
static int64_t number(CFDictionaryRef p,CFStringRef key){
    return p ? value(CFDictionaryGetValue(p,key)):missing;
}
static double idleSeconds(io_service_t hid){
    if(!hid)return -1;
    auto obj=IORegistryEntryCreateCFProperty(hid,CFSTR("HIDIdleTime"),kCFAllocatorDefault,0);
    auto ns=value(obj);
    if(obj)CFRelease(obj);
    return ns<0 ? -1 : ns/1e9;
}
struct Load {
    host_cpu_load_info_data_t prev{};
    bool first=true;
    unsigned long long prevBusy=0;
    double then=0;
    mach_port_t host=mach_host_self();
    ~Load(){mach_port_deallocate(mach_task_self(),host);}
    void read(Reading &s){
        host_cpu_load_info_data_t cur{};
        mach_msg_type_number_t n=HOST_CPU_LOAD_INFO_COUNT;
        if(host_statistics(host,HOST_CPU_LOAD_INFO,(host_info_t)&cur,&n)==KERN_SUCCESS){
            unsigned total=0,idle=0;
            for(int i=0;i<CPU_STATE_MAX;i++){
                unsigned d=cur.cpu_ticks[i]-prev.cpu_ticks[i];
                total+=d;if(i==CPU_STATE_IDLE)idle=d;
            }
            if(!first && total && idle<=total)s.cpu=100.0*(total-idle)/total;
            first=false;prev=cur;
        }else first=true;
        char line[256]={};size_t len=sizeof(line)-1;
        unsigned long long busy;
        double t=now();
        if(!sysctlbyname("machdep.sm8750_gpu_busy",line,&len,nullptr,0) &&
           sscanf(line,"busy_us %llu",&busy)==1){
            if(then && t>then && busy>=prevBusy)s.gpu=std::min(100.,(busy-prevBusy)/((t-then)*10000.));
            then=t;prevBusy=busy;
        }else then=0;
    }
};
struct Power {
    double load=-1, pack=-1, discharge=-1, input=-1;
    int64_t errors=-1, cycles=-1, timeouts=-1, ucsi=-1;
    bool clean=false;
    Power()=default;
    Power(io_service_t er,io_service_t bat){
        Props e(er),b(bat);
        CFTypeRef o=b.p ? CFDictionaryGetValue(b.p,CFSTR("PowerTelemetryData")):nullptr;
        if(!o || CFGetTypeID(o)!=CFDictionaryGetTypeID())return;
        auto t=(CFDictionaryRef)o;
        auto mw=number(t,CFSTR("SystemLoad")),in=number(t,CFSTR("SystemPowerIn")),bp=number(t,CFSTR("BatteryPower"));
        auto ua=number(e.p,CFSTR("PackDischargeCurrentUA")),uv=number(e.p,CFSTR("PackVoltageUV"));
        errors=number(e.p,CFSTR("BatteryErrors"));cycles=number(e.p,CFSTR("RefreshCycles"));
        timeouts=number(e.p,CFSTR("BatteryTimeouts"));ucsi=number(e.p,CFSTR("UCSITimeouts"));
        if(mw==missing || in==missing || bp==missing || ua==missing || uv==missing)return;
        load=mw; input=in; discharge=-double(bp); pack=double(ua)*uv/1e9;
        clean=errors>=0 && cycles>=0 && timeouts>=0 && ucsi>=0 && number(e.p,CFSTR("TelemetryValid"))==1 &&
            number(e.p,CFSTR("Y700InputPort"))==0 &&
            number(e.p,CFSTR("LongPortOnline"))==0 && number(e.p,CFSTR("ShortPortOnline"))==0 &&
            number(e.p,CFSTR("ConnectorStatusKnown"))==1 && number(e.p,CFSTR("ExternalOnline"))==0 && number(e.p,CFSTR("USBConnected"))==0 &&
            number(b.p,CFSTR("ExternalConnected"))==0 && number(b.p,CFSTR("IsCharging"))==0 &&
            in>=0 && in<=100 && mw>0 && discharge>0 && pack>0 &&
            std::abs(load-discharge)<=std::max(30.,discharge*.10) &&
            std::abs(pack-discharge)<=std::max(30.,discharge*.10);
    }
};

static double peakLoad(Load &load,soc::Cores &core) {
    static_assert(CPU_STATE_MAX==4);
    natural_t count=0;
    processor_info_array_t array=nullptr;
    mach_msg_type_number_t words=0;
    if(host_processor_info(load.host,PROCESSOR_CPU_LOAD_INFO,&count,&array,&words)!=KERN_SUCCESS || !array)
        return -1;
    double peak=-1;
    if(count==8 && words==count*PROCESSOR_CPU_LOAD_INFO_COUNT) {
        const auto *info=reinterpret_cast<processor_cpu_load_info_t>(array);
        soc::Cores::Ticks t{};
        for(unsigned c=0;c<8;c++)
            for(unsigned k=0;k<CPU_STATE_MAX;k++)t[c][k]=info[c].cpu_ticks[k];
        peak=core.update(t,CPU_STATE_IDLE);
    }
    vm_deallocate(mach_task_self(),reinterpret_cast<vm_address_t>(array),words*sizeof(integer_t));
    return peak;
}
struct Services {
    io_service_t th=match("Sm8750Thermal"), hid=match("IOHIDSystem"),
                 bat=match("AppleSmartBattery"), er=match("ErhaiPower");
    ~Services(){for(auto port:{th,hid,bat,er})if(port)IOObjectRelease(port);}
};
static bool readThermals(io_service_t service,soc::Sample &s,std::array<int64_t,2> &ceiling) {
    Props t(service);
    auto get=[&](CFStringRef k){return number(t.p,k);};
    if(get(CFSTR("cpu0-max-khz"))!=3532800 || get(CFSTR("cpu1-max-khz"))!=4320000 ||
       get(CFSTR("cpu0-can-set"))!=1 || get(CFSTR("cpu1-can-set"))!=1) return false;
    s.r.cpuC=get(CFSTR("hottest-cpu-deci-c"))/10.;
    s.r.gpuC=get(CFSTR("gpu-temp-deci-c"))/10.;
    s.r.skin=get(CFSTR("skin-mC"))/1000.;
    const auto a=get(CFSTR("cpu0-cooling-state")),b=get(CFSTR("cpu1-cooling-state")),g=get(CFSTR("gpu-cooling-state"));
    s.cooling=a||b||g;
    ceiling={get(CFSTR("cpu0-ceiling-khz")),get(CFSTR("cpu1-ceiling-khz"))};
    const int lit=litProfile();
    s.screen=lit>=0;
    s.lowPower=lit || get(CFSTR("low-power-mode"))!=0;
    return true;
}
