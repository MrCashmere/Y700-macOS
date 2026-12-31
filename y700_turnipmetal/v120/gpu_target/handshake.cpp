// SPDX-License-Identifier: LicenseRef-MITNC-1.1
// Run the actual G120 connect/call functions against a scripted platform boundary.
// This is not IOServiceOpen on a real kernel or an authorization test.
#include "gpu_abi.h"
#include "A830Regs.h"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <cstddef>
#include <initializer_list>
namespace shader {
#include "shader_ids.inc"
}
using io_service_t=int;
using kern_return_t=int;
constexpr int KERN_SUCCESS=0,kIOReturnBadMessageID=9;
int connection,opens,closes,queries,openStatus,queryStatus;
GpuInfo facts{},reply{};
size_t returnedBytes;
int mach_task_self(){return 5;}
int IOServiceOpen(int service,int task,unsigned type,int *value){
    assert(service==72 && task==5 && type==GpuOpenType);++opens;
    if(openStatus)return openStatus;
    *value=7;return KERN_SUCCESS;
}
void IOServiceClose(int c){assert(c==7);++closes;}
int IOConnectCallMethod(int c,GpuMethod method,const void*,int,const void *in,size_t inBytes,
                        void*,void*,void *out,size_t *size){
    ++queries;assert(c==7 && method==GpuMethodInfo && !in && !inBytes && *size==sizeof(GpuInfo));
    memcpy(out,&reply,sizeof reply);*size=returnedBytes;return queryStatus;
}
#include "call.inc"
#include "connect.inc"
int main() {
    static_assert(GpuOpenType==(0x41330000 | GpuAbiVersion));
    static_assert(A830_UCHE_TRAP_ADDR==shader::ucheTrapBase);
    unsigned n=0,accepted=0;
    for(int a:{0,1})for(int b:{0,1})for(size_t len:{sizeof(GpuInfo),sizeof(GpuInfo)-1})
    for(uint32_t chip:{shader::chipID,uint32_t(0)})for(uint64_t trap:{shader::ucheTrapBase,uint64_t(0)}) {
        opens=closes=queries=0;openStatus=a;queryStatus=b;returnedBytes=len;
        reply.chip_id=chip;reply.uche_trap_base=trap;
        bool ok=connect(72),want=!a && !b && len==sizeof(GpuInfo) && chip==shader::chipID && trap==shader::ucheTrapBase;
        assert(ok==want && opens==1 && queries==(!a) && closes==(!a && !want));
        accepted+=ok;++n;
    }
    assert(n==32 && accepted==1);
    std::printf("G120 connect/call: %u scripted IOKit outcomes, %u compatible, %u refused\n",n,accepted,n-accepted);
}
