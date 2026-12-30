// SPDX-License-Identifier: LicenseRef-MITNC-1.1
// Minimal host types; no MMIO or real kernel primitives.
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <stdlib.h>
#define SM8750_RPMH_MAX_PROXIES 8
struct sm8750_rpmh_proxy {uint32_t voter,addr,level;};
struct entry {uint32_t addr,wake_val;};
struct sm8750_rpmh_cache {struct sm8750_rpmh_proxy proxies[8];struct entry entries[8];unsigned count;};
#include "provider-helpers.inc"
typedef int kern_return_t,boolean_t;
enum { FALSE=0,KERN_SUCCESS=0,KERN_FAILURE=5,KERN_OPERATION_TIMED_OUT=49,KERN_RESOURCE_SHORTAGE=3 };
static struct sm8750_rpmh_cache sm8750_rpmh_cache;
static void *sm8750_rsc_drv2;
struct sm8750_rpmh_cmd {uint32_t addr,data,wait;};
struct sm8750_rpmh_tx_diag {unsigned placeholder;};
static unsigned init,attempt,release,error,success,allow,fail,sent,word,address,waitbit;
#define sm8750_rpmh_tx_err error
#define sm8750_rpmh_tx_count success
static void sm8750_rpmh_ensure_init(void){init++;}
static int sm8750_rpmh_lock_acquire(boolean_t *s){attempt++;*s=1;return allow;}
static void sm8750_rpmh_lock_release(boolean_t s){if(s!=1)abort();release++;}
static int sm8750_rpmh_amc_send_chunk_locked(const struct sm8750_rpmh_cmd*c,unsigned n,struct sm8750_rpmh_tx_diag*d){
 if(n!=1 || !d)abort();
 sent++;word=c->data;address=c->addr;waitbit=c->wait;return fail?5:0;}
#include "provider-function.inc"
void reset_provider(void){memset(&sm8750_rpmh_cache,0,sizeof(sm8750_rpmh_cache));init=attempt=release=error=success=fail=sent=word=address=waitbit=0;allow=1;sm8750_rsc_drv2=&allow;}
void env_provider(unsigned present,unsigned ok,unsigned f){sm8750_rsc_drv2=present?&allow:NULL;allow=ok;fail=f;}
void add_own(unsigned addr,unsigned val){unsigned i=sm8750_rpmh_cache.count++;if(i>=8)abort();sm8750_rpmh_cache.entries[i]=(struct entry){addr,val};}
unsigned counters(unsigned k){unsigned q[]={init,attempt,release,error,success,sent,address,word,waitbit};return q[k];}
unsigned raised(unsigned a,unsigned own){return sm8750_rpmh_raised(&sm8750_rpmh_cache,a,own);}
unsigned occupied(void){unsigned n=0;for(unsigned i=0;i<8;i++)n+=(sm8750_rpmh_cache.proxies[i].level!=0);return n;}
