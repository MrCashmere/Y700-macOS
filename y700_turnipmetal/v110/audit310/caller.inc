// SPDX-License-Identifier: LicenseRef-MITNC-1.1
// Host seams only: allocation, cmd-db read and transaction outcomes; never opens a device.
#include <cstdlib>
#include <cstring>
#include <cstdint>
#include "QcomRpmh.h"
using kern_return_t = int;
constexpr unsigned kCmdDbSize = 0x20000;
#include "ident.inc"
static QcomRpmhResource gCx, gMx;
static unsigned char db[kCmdDbSize];
static unsigned noalloc, noread, failmask, nc, na, nf, nr;
static unsigned calls[16][3];
static void *IOMallocData(unsigned n){++na;return noalloc?nullptr:std::malloc(n);}
static void IOFreeData(void *p,unsigned){++nf;std::free(p);}
static bool readCmdDb(unsigned char*p){++nr;if(noread)return false;std::memcpy(p,db,sizeof(db));return true;}
static void say(const char*,...) {}
extern "C" int sm8750_rpmh_proxy_arc(uint32_t v,uint32_t a,uint32_t l){
 if(nc>=16) std::abort();
 auto &e=calls[nc];e[0]=v;e[1]=a;e[2]=l;return ((1u<<nc++)&failmask)?1:0;
}
#include "consumer.inc"
extern "C" {
void reset_case(){noalloc=noread=failmask=nc=na=nf=nr=0;gCx={};gMx={};std::memset(db,0,sizeof(db));}
void load_db(const void*p,unsigned n){if(n>sizeof(db))std::abort();std::memcpy(db,p,n);}
void faults(unsigned a,unsigned r,unsigned mask){noalloc=a;noread=r;failmask=mask;}
int apply_vote(int on){return soccpProxy(on);}
unsigned observe(unsigned k){const unsigned vals[]={nc,na,nf,nr,gCx.address,gMx.address};return vals[k];}
unsigned field(unsigned i,unsigned j){return calls[i][j];}
}
