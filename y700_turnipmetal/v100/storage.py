# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Port UFS queue efficiency and wait-before-recovery to the FC source candidate."""
import io
import json
from pathlib import Path
import shutil
import subprocess as sp
import sys
import tarfile

HERE=Path(__file__).resolve().parent
ROOT=HERE.parents[1]
BASE='7fd1e81b41c9795f7cb82776fdac843db0c66813'
UFS=Path('y700-macos/drivers/soc/ufs')


def edit(s,a,b):
    if s.count(a)!=1:raise ValueError('unexpected FC UFS source at '+a[:50])
    return s.replace(a,b)


def stage(root,up,out):
    out.mkdir()
    raw=sp.check_output(['git','-C',root,'archive',BASE,'--',str(UFS)])
    with tarfile.open(fileobj=io.BytesIO(raw)) as arc:arc.extractall(out,filter='data')
    d=out/UFS
    p=d/'UfsAsyncQueue.h';s=p.read_text()
    # Origin: fixed OnePlus 1.0, same underlying UfsAsyncEngine; the FC
    # keeps its independent sparse CPU-QoS tail and board storage setup.
    trigger='    if (!anyExpired) {\n      armedDeadline = nextEarliestLocked ();'
    new='''    // FC: the doorbell can complete before the timeout worker even if
    // the completion IRQ is delayed. Reap under the existing locks first.
    if (anyExpired) {
      const uint32_t done = queue.completedMask (outstanding);
      if (done) reapLocked (done, now, d, &cbCount);
      const uint64_t remaining = nextEarliestLocked ();
      anyExpired = remaining && now >= remaining;
    }
'''+trigger
    s=edit(s,trigger,new)
    s=edit(s,'      port.unlockTimeout ();\n      return 0;\n    }\n    beginRecoveryLocked',
              '      port.unlockTimeout ();\n      if (cbCount || d.wakeCount) deliver (d, cbCount);\n      return d.wakeCount + cbCount;\n    }\n    beginRecoveryLocked')
    s=edit(s,'  unsigned finishRecovery (bool ok, bool stopped)','  __attribute__((noinline)) unsigned finishRecovery (bool ok, bool stopped)')
    s=edit(s,'    unsigned prep[kUfsMaxSlots], preps = 0;','    uint32_t prep = 0;')
    s=edit(s,'      prep[preps++] = s;','      prep |= 1u << s;')
    s=edit(s,'    for (unsigned i = 0; i < preps; ++i) port.prepareRequeue (prep[i]);','    for (unsigned slot = 0; slot < maxSlots; ++slot)\n      if ((prep >> slot) & 1u) port.prepareRequeue (slot);')
    s=edit(s,'    requeued += preps;','    requeued += __builtin_popcount (prep);')
    # Existing FC A/B experiment: promote the thoroughly exercised local
    # empty-ring hint into the candidate itself; all actual pops stay locked.
    sys.path.insert(0,str(root))
    from y700_perf.ufs_delivery.test import with_empty_hint
    p.write_text(with_empty_hint(s))
    shutil.copyfile(HERE/'StorageVote.h',d/'StorageVote.h')
    shutil.copyfile(up/'drivers/common/include/Sm8750Bandwidth.h',d/'Sm8750Bandwidth.h')
    p=d/'NativeUfs.cpp';s=p.read_text()
    s=edit(s,'#include <LogLine.h>','#include <LogLine.h>\n#include "Sm8750Bandwidth.h"\n#include "StorageVote.h"')
    s=edit(s,'void sm8750_cpuidle_latency_release (int handle);','void sm8750_cpuidle_latency_release (int handle);\nvoid sm8750_cpu_storage_boost (bool busy);')
    s=edit(s,'struct XnuCpuQosPort {','''static uint32_t gQualifiedStoragePeak;
static y700::storage::Lease gStorageLease;
static void y700StorageVote(uint32_t peak) { sm8750_bandwidth(SM8750_BANDWIDTH_STORAGE, 0, peak); }

struct XnuCpuQosPort {''')
    s=edit(s,'  int hold (uint32_t limitUs) { return sm8750_cpuidle_latency_hold (limitUs); }\n  void release (int handle) { sm8750_cpuidle_latency_release (handle); }',
              '''  int hold (uint32_t limitUs) {
    const int handle = sm8750_cpuidle_latency_hold (limitUs);
    gStorageLease.begin(handle, __atomic_load_n(&gQualifiedStoragePeak,__ATOMIC_ACQUIRE), y700StorageVote, sm8750_cpu_storage_boost);
    return handle;
  }
  void release (int handle) {
    gStorageLease.end(y700StorageVote, sm8750_cpu_storage_boost);
    sm8750_cpuidle_latency_release (handle);
  }''')
    s=edit(s,'      gLinkSnapshot = ufs_reset::take (port);','''      gLinkSnapshot = ufs_reset::take (port);
      __atomic_store_n(&gQualifiedStoragePeak,y700::storage::knownPeak(gLinkSnapshot),__ATOMIC_RELEASE);''')
    p.write_text(s)
    p=d/'NativeUfs.json';j=json.loads(p.read_bytes())
    j['libraries'].update({'org.erhai.driver.Sm8750Gpu':'1.0.0','org.erhai.driver.Sm8750Thermal':'1.0.0'})
    p.write_text(json.dumps(j,indent=2,ensure_ascii=False)+'\n')
    # Use prior FC test verbatim except append the three upstream delayed-IRQ
    # cases. BSD-2-Clause-Patent license and original file notices are kept.
    test=d/'tests/async_queue.cpp'
    s=test.read_text(); source=(up/'drivers/soc/ufs/tests/async_queue.cpp').read_text()
    start=source.index('  // Timeout reap-before-recover:')
    end=source.index('  testCpuQosLifecycle ();',start)
    test.write_text(edit(s,'  testCpuQosLifecycle ();', source[start:end]+'  testCpuQosLifecycle ();'))
    return d


def exercise(d,out,cxx):
    flags=['-std=c++17','-O1','-pthread','-Wall','-Wextra','-Werror','-fsanitize=address,undefined','-fno-sanitize-recover=all']
    # All original queue cases + upstream deadline regressions + FC delivery
    # A/B measurement/reentry/parallel cases exercise the actual staged header.
    sp.run([cxx,*flags,'-I',d,'-DUSE_HINT=1',ROOT/'y700_perf/ufs_delivery/delivery.cpp','-o',out/'ufs-delivery'],check=True)
    sp.run([out/'ufs-delivery'],check=True)
    sp.run([cxx,*flags,'-I',d,HERE/'ufs-lease.cpp','-o',out/'ufs-lease'],check=True)
    sp.run([out/'ufs-lease'],check=True)
