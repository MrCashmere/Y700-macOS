// SPDX-License-Identifier: LicenseRef-MITNC-1.0
// Direct NIR-pass fixture: never executes an address or accesses a device.
#include "nir.h"
#include "nir_builder.h"
#include "nir_serialize.h"
#include "util/blob.h"
#include <string.h>
#include <stdlib.h>
#include <stdio.h>
int main(int argc,char**argv) {
   if(argc!=4) return 2;
   unsigned elements=atoi(argv[1]),branches=atoi(argv[2]);
   if(elements<2||elements>3000||branches>800) return 2;
   glsl_type_singleton_init_or_ref();
   const nir_shader_compiler_options opts={0};
   nir_builder b=nir_builder_init_simple_shader(MESA_SHADER_COMPUTE,&opts,"fc-copy-prop");
   nir_variable *v=nir_local_variable_create(b.impl,glsl_array_type(glsl_uint_type(),elements,0),"local");
   nir_def *w=nir_channel(&b,nir_load_workgroup_id(&b),0);
   for(unsigned i=0;i<elements;i++)
      nir_store_array_var_imm(&b,v,i,nir_imm_int(&b,3*i+1),1);
   for(unsigned i=0;i<branches;i++) {
      nir_if *cond=nir_push_if(&b,nir_ult(&b,nir_imm_int(&b,i),w));
      nir_deref_instr*d=nir_build_deref_cast(&b,nir_imm_int64(&b,4096ull+4ull*i),nir_var_mem_global,glsl_uint_type(),4);
      nir_store_deref(&b,d,nir_imm_int(&b,i),1); nir_pop_if(&b,cond);
   }
   nir_def *r=nir_load_array_var(&b,v,nir_umod_imm(&b,w,elements));
   nir_build_store_global(&b,r,nir_imm_int64(&b,1024),.align_mul=4);
   nir_opt_copy_prop_vars(b.shader);
   // VmHWM is this executable's address-space high-water mark; unlike getrusage
   // it does not include the resident size inherited from the Python launcher.
   long peak=0;char line[256];FILE*status=fopen("/proc/self/status","r");if(!status)return 2;
   while(fgets(line,sizeof(line),status))if(!strncmp(line,"VmHWM:",6)){
      if(sscanf(line+6,"%ld",&peak)!=1)peak=0;
      break;
   }
   fclose(status);if(peak<=0)return 2;
   struct blob result;blob_init(&result);nir_serialize(&result,b.shader,true);
   FILE *out=fopen(argv[3],"wb");if(!out)return 2;
   if(fwrite(result.data,1,result.size,out)!=result.size||fclose(out))return 2;
   printf("{\"peak_rss_kib_through_pass\":%ld,\"serialized_bytes\":%zu}\n",peak,result.size);
   blob_finish(&result);ralloc_free(b.shader);glsl_type_singleton_decref();return 0;
}
