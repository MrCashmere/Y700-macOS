// SPDX-License-Identifier: LicenseRef-MITNC-1.1
// Pure userland bench header. Never enable a kernel trace or read an actual ring.
#include "FrameTraceAnalyze.h"
int result(const ErhaiTraceEntry*g,size_t ng,const ErhaiTraceEntry*d,size_t nd,double hz,const char *path){
    ErhaiTraceSummary s;int rc=erhaiTraceAnalyzeEntries(g,ng,0,d,nd,0,625,12,hz,&s);
    if(rc)return rc;
    FILE *fp=fopen(path,"w");if(!fp)return -10;
    erhaiPrintTraceSummaryJson(fp,&s);return fclose(fp);
}
int first(const ErhaiTraceEntry*d,size_t n,uint64_t t,uint64_t*show,uint64_t*sub){
    return erhaiTraceFindFirstShown(d,n,t,show,sub);
}
int unpack(const ErhaiTraceEntry*d,uint32_t cap,uint64_t next,uint64_t*times,int*wrapped){
    ErhaiTraceHeader h={.magic=ERHAI_TRACE_MAGIC,.version=ERHAI_TRACE_VERSION,.entryBytes=sizeof(*d),.capacity=cap,.next=next};
    size_t sz=sizeof(h)+cap*sizeof(*d);uint8_t*buf=calloc(1,sz);if(!buf)return -5;
    memcpy(buf,&h,sizeof(h));if(cap)memcpy(buf+sizeof(h),d,cap*sizeof(*d));
    ErhaiTraceEntry*entries=NULL;size_t n=0;int rc=erhaiTraceDecode(buf,sz,NULL,&entries,&n,wrapped);
    for(size_t i=0;!rc && i<n;++i)times[i]=entries[i].t;
    free(entries);free(buf);return rc?rc:(int)n;
}
