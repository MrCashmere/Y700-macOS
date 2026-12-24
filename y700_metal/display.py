# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Only ask an isolated, signed driver for PM4. No IOKit opens or GPU submits."""
from pathlib import Path
import subprocess, tempfile
fixture=Path('cpp/pm4-a740/tests/pm4_a740_test.cpp').read_text()
prefix=fixture[:fixture.index('void test_standalone_scanout()')].replace('NM_BACKEND_LINUX_MSM','NM_BACKEND_XNU_ADRENO')
body=r"""
}
#include <dlfcn.h>
int main(int argc, const char **argv) {
    assert(argc==2);
    void *h=dlopen(argv[1],RTLD_NOW|RTLD_LOCAL);
    if (!h) { fprintf(stderr,"%s\n",dlerror()); return 1; }
    auto emit=(decltype(&nm_pm4_a740_emit_batch_inprocess_borrowed))dlsym(h,"nm_pm4_a740_emit_batch_inprocess_borrowed");
    auto release=(decltype(&nm_pm4_a740_release_borrowed))dlsym(h,"nm_pm4_a740_release_borrowed");
    assert(emit && release);
    static_assert(NM_ADRENO830_CHIP_ID==0x44050001);
    for (unsigned w : {1904u,3040u}) {
        unsigned height=w==1904 ? 3040 : 1904;
        unsigned pitch=(w*4+255)&~255u;
        constexpr uint64_t gen=7, base=0x100100000ull;
        auto surface=make_res(1,NM_RES_EXTERNAL_IOSURFACE,base,(pitch*height+4095)&~4095u,gen,
                              NM_FMT_BGRA8_UNORM,w,height,pitch,NM_LAYOUT_LINEAR);
        surface.visibility.capability_flags=NM_VIS_SCANOUT_COMPATIBLE;
        NmCommandRecord cmd{};
        cmd.opcode=NM_CMD_PRESENT_SCANOUT;
        cmd.flags=NM_CMD_FLAG_SAFE_SPLIT_POINT;
        cmd.resource_count=1;
        cmd.inline_args[0]=base;
        cmd.inline_args[1]=w;
        cmd.inline_args[2]=height;
        cmd.inline_args[3]=pitch;
        cmd.inline_args[4]=NM_FMT_BGRA8_UNORM;
        NmPm4EmitConfig cfg{65536,256,1024,128,NM_ADRENO830_CHIP_ID,0};
        NmPm4SegmentedResult out{};
        auto b=build_batch(gen,{cmd},{surface},{{0,0,0,base,1,0}},{},{});
        assert(emit(b.data(),b.size(),gen+1,&cfg,&out)!=NM_EMIT_OK);
        release();
        std::vector<uint32_t> first;
        unsigned events=0, waits=0, packets=0;
        for (unsigned frame=0; frame<120; ++frame) {
            out={};
            assert(emit(b.data(),b.size(),gen,&cfg,&out)==NM_EMIT_OK);
            assert(out.segment_count==1 && out.segments[0].word_count==out.word_count && out.word_count);
            assert(out.bo_ref_count==1 && out.bo_refs[0].id==1);
            assert(out.reloc_count==1 && out.relocs[0].expected_va==base);
            assert(out.segments[0].flags & NM_IB_SEG_HAS_POST_BARRIER);
            if(!frame) {
                first.assign(out.words,out.words+out.word_count);
                for(size_t i=0;i<first.size();) {
                    uint32_t head=first[i++], type=head>>28;
                    assert(type==7 || type==4);
                    unsigned n=(type==7 ? head&0x3fff : head&0x7f);
                    assert(i+n<=first.size());
                    if(type==7) {
                        unsigned op=(head>>16)&127;
                        waits+=op==0x26;
                        events+=op==0x46;
                    }
                    ++packets;
                    i+=n;
                }
                assert(events && waits);
            } else {
                assert(out.word_count==first.size());
                assert(memcmp(first.data(),out.words,first.size()*4)==0);
            }
            release();
        }
        printf("PASS %ux%u pitch=%u repeated=120 dwords=%zu packets=%u events=%u waits=%u post_barrier=1 stale_rejected=1\n",
               w,height,pitch,first.size(),packets,events,waits);
    }
}
"""
with tempfile.TemporaryDirectory() as td:
    f=Path(td)/'display.cpp'
    f.write_text(prefix+body)
    outputs=[]
    for arch,dist in [('arm64','host-dist'),('arm64e','dist')]:
        exe=f.with_name(arch)
        bundle=Path('build',dist,'NativeAdrenoMetal.bundle').resolve()
        subprocess.run(['codesign','--verify','--deep','--strict',bundle],check=True)
        subprocess.run(['xcrun','clang++','-target',arch+'-apple-macos14.0','-std=c++20','-O2',
          '-DNM_PM4_ENABLE_A8XX=1','-Ischema/include','-Icpp/pm4-a740/include',
          '-Icpp/pm4-a740/third_party/mesa-registers/generated',f,'-o',exe],check=True)
        out=subprocess.check_output([exe,bundle/'Contents/MacOS/NativeAdrenoMetal'],text=True)
        print(arch,out,sep='\n',end='',flush=True)
        outputs.append(out)
    assert outputs[0]==outputs[1]
