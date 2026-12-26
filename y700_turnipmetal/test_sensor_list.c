// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "SensorsLoad.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static void put32(uint8_t *p, uint32_t value) {
    for (unsigned i=0; i<4; ++i) p[i]=(uint8_t)(value>>(8*i));
}

static void check(const char *first, const char *second, unsigned dirs, unsigned wanted) {
    const char *paths[]={first,second};
    uint8_t data[512]={0};
    const unsigned n=second?2:1;
    unsigned names=0;
    const unsigned start=SSP_HEADER+n*SSP_ENTRY;
    for (unsigned i=0;i<n;++i) {
        uint8_t *entry=data+SSP_HEADER+i*SSP_ENTRY;
        put32(entry+16,names);
        const size_t size=strlen(paths[i])+1;
        assert(start+names+size<sizeof data);
        memcpy(data+start+names,paths[i],size);
        names+=(unsigned)size;
    }
    const unsigned body=start+names;
    unsigned total=body;
    for (unsigned i=0;i<n;++i) {
        uint8_t *entry=data+SSP_HEADER+i*SSP_ENTRY;
        if (dirs&(1u<<i)) put32(entry+20,SSP_DIRECTORY);
        else { put32(entry,total++); put32(entry+8,1); }
    }
    unsigned sum=0;
    for (unsigned i=SSP_HEADER;i<body;++i) sum+=data[i];
    memcpy(data,"SSCPACK1",8);
    put32(data+8,n); put32(data+12,names); put32(data+16,total); put32(data+24,sum);
    SspPack pack={0};
    assert(sl_check(data,total,&pack)==SL_OK);
    assert(sl_contents(&pack)==wanted);
    assert(sl_check(data,total-1,&pack)==SL_INVALID);
    data[24]^=1;
    assert(sl_check(data,total,&pack)==SL_INVALID);
}
int main(void) {
    const char *odm="/odm/etc/sensor/config/json_list", *vendor="/vendor/etc/sensors/config/json.lst";
    check(odm,NULL,0,SL_HAS_JSON_LIST);
    check(vendor,NULL,0,SL_HAS_JSON_LIST);
    for (unsigned dirs=0;dirs<4;++dirs) check(odm,vendor,dirs,dirs==3?0:SL_HAS_JSON_LIST);
    check("/vendor/etc/sensors/config/json.lst.bak",NULL,0,0);
    check("/vendor/etc/sensors/config/json.lst/leaf",NULL,0,0);
    check("/sys/devices/soc0/soc_id",vendor,0,SL_HAS_SOC0|SL_HAS_JSON_LIST);
    check(vendor,"/vendor/etc/sensors/sns_reg_config",1,SL_HAS_REG_CONFIG);
    puts("PASS sensor list file bits, aliases, directories, unrelated flags and invalid tables");
}
