# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Exercise real CPU/storage call sites independently of the provider's C++ TU."""
import subprocess as sp


def between(text, first, after):
    if text.count(first)!=1: raise ValueError('changed caller boundary: '+first)
    i=text.index(first)
    return text[i:text.index(after,i+len(first))]


def make(s,out):
    # The extracts retain the copyright notices of the pinned originals.
    cpu=(s/'drivers/soc/thermal/SchedulerCallbacks.inc').read_text()
    ufs=(s/'drivers/soc/ufs/NativeUfs.cpp').read_text()
    cp=out/'production-frequency.cpp'
    cp.write_text(cpu.splitlines()[0] +
        '\n#include "Sm8750Bandwidth.h"\n#include "Governor.h"\nusing namespace sm8750thermal;\n'
        'static struct { uint32_t curKhz[2]; } schedState;\n' +
        between(cpu,'void setFrequency(', 'governor::ThreadLoad *threadLoad(') +
        'void cpu_frequency(unsigned d, unsigned f) { setFrequency(d, f); }\n')
    storage=out/'production-storage.cpp'
    storage.write_text('\n'.join(ufs.splitlines()[:2])+'\n// Extracted from pinned NativeUfs.cpp. See original LICENSE in drivers/soc/ufs.\n' +
        '#include "Sm8750Bandwidth.h"\nstatic int result; static bool boosted;\n'
        'static int sm8750_cpuidle_latency_hold(uint32_t){return result;}\n'
        'static void sm8750_cpuidle_latency_release(int){}\n'
        'static void sm8750_cpu_storage_boost(bool b){boosted=b;}\n' +
        between(ufs,'static constexpr uint32_t kUfsMemoryKbps','struct XnuCpuQosPort') +
        'struct Port {\n'+between(ufs,'  int hold (uint32_t limitUs)', '  bool wanted ()')+'};\n'
        'int storage_take(int r){result=r; return Port{}.hold(129);}\n'
        'void storage_drop(int h){Port{}.release(h);}\n'
        'bool storage_boosted(){return boosted;} unsigned storage_peak(){return kUfsMemoryKbps;}\n')
    return cp,storage


def guard(cxx,s,out):
    # Same C calling convention, different numeric meaning. Test both unsafe
    # directions at link time; unrelated link failures are not acceptable.
    v5=s/'drivers/common/include'; old=out/'old'; old.mkdir()
    (old/'Sm8750Bandwidth.h').write_text('#include <stdint.h>\nextern "C" void sm8750_bandwidth(unsigned,uint32_t,uint32_t);\nextern "C" int sm8750_bandwidth_settle();\n')
    caller=out/'caller.cpp'; provider=out/'provider.cpp'
    caller.write_text('#include "Sm8750Bandwidth.h"\nint main(){sm8750_bandwidth(0,0,0);return sm8750_bandwidth_settle();}\n')
    provider.write_text('#include "Sm8750Bandwidth.h"\nextern "C" void sm8750_bandwidth(unsigned,uint32_t,uint32_t){}\nextern "C" int sm8750_bandwidth_settle(){return 0;}\n')
    for a,header in [('old',old),('v5',v5)]:
        for role,src in [('client',caller),('provider',provider)]:
            sp.run([cxx,'-I',header,'-c',src,'-o',out/(a+role+'.o')],check=True)
    for a in ['old','v5']:
        for b in ['old','v5']:
            exe=out/'vote-link'
            link=sp.run([cxx,out/(a+'client.o'),out/(b+'provider.o'),'-o',exe],capture_output=True,text=True)
            if a==b:
                link.check_returncode(); sp.run([exe],check=True)
            else:
                missing=('sm8750_bandwidth','sm8750_bandwidth_settle') if a=='old' else ('y700_tm100_bandwidth5_vote','y700_tm100_bandwidth5_settle')
                if link.returncode==0 or not all(n in link.stderr for n in missing):
                    raise RuntimeError('mismatched vote provider not rejected for expected reason: '+link.stderr)
    print('PASS exact-link positive controls and both directions of legacy/v5 ABI mismatch',flush=True)

def fc_methods(ufs,out):
    # Keep both independent FC and reference UFS clients in the same test.
    # Use the same actual FC relative include hierarchy as the staged driver.
    text=(ufs/'NativeUfs.cpp').read_text()
    first=between(text,'static uint32_t gQualifiedStoragePeak;', 'struct XnuCpuQosPort')
    port=between(text,'  int hold (uint32_t limitUs)', '  bool wanted ()')
    assign=[x.strip() for x in text.splitlines() if '__atomic_store_n(&gQualifiedStoragePeak,' in x]
    if len(assign)!=1: raise ValueError('ambiguous FC UFS qualification publish site')
    dst=out/'fc-production-ufs.cpp'
    dst.write_text('\n'.join(text.splitlines()[:2])+'\n// Actual FC excerpts; original licensing retained in fc_ufs.\n' +
        f'#include "{ufs.resolve()/"Sm8750Bandwidth.h"}"\n#include "{ufs.resolve()/"StorageVote.h"}"\n' +
        'static int result, released=-1; static bool boosted;\n' +
        'static int sm8750_cpuidle_latency_hold(uint32_t){return result;}\n' +
        'static void sm8750_cpuidle_latency_release(int h){released=h;}\n' +
        'static void sm8750_cpu_storage_boost(bool b){boosted=b;}\n' + first +
        'struct Port {\n'+port+'};\n' +
        'void fc_snapshot(unsigned gear){ufs_reset::Snapshot gLinkSnapshot{};gLinkSnapshot.taken=true;gLinkSnapshot.localOk=~0u;\n'+
        'gLinkSnapshot.local[7]=gLinkSnapshot.local[8]=gear;gLinkSnapshot.local[9]=gLinkSnapshot.local[10]=2;\n'+
        'gLinkSnapshot.local[13]=2;gLinkSnapshot.local[ufs_reset::kPwrModeAt]=0x11;\n'+assign[0]+'}\n'+
        'int fc_take(int r){result=r;return Port{}.hold(129);}\n' +
        'void fc_drop(int h){Port{}.release(h);}\nbool fc_boosted(){return boosted;}\nint fc_released(){return released;}\n')
    return dst
