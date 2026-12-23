// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include <stdio.h>
#include <assert.h>
#include <string.h>
#include "SensorsLoad.h"
static uint8_t bytes[SL_MAX_BYTES];
int main(int argc,char **argv){
    assert(argc==2 && !strcmp(SL_PATH,"EFI/DARWIN/erhai-sensors.pack"));
    FILE *f=fopen(argv[1],"rb");
    assert(f);
    size_t n=fread(bytes,1,sizeof bytes,f);
    assert(feof(f) && n && !ferror(f));
    fclose(f);
    SspPack p;
    assert(sl_check(bytes,n,&p)==SL_OK);
    unsigned flags=sl_contents(&p);
    printf("SSC pack entries %u, contents %x\n",p.count,flags);
    assert((flags&(SL_HAS_REG_CONFIG|SL_HAS_REGISTRY))==(SL_HAS_REG_CONFIG|SL_HAS_REGISTRY));
    assert((flags&SL_HAS_SOC0) && ssp_find(&p,"/vendor/etc/sensors/config/json.lst")>=0);
    assert(ssp_find(&p,"/vendor/etc/sensors/config/pakala_bu52053nvx_0.json")>=0);
    assert(sl_check(bytes,n-1,&p)==SL_INVALID);
    puts("PASS sensor loader, registry, BU52053NVX, truncated package rejection");
}
