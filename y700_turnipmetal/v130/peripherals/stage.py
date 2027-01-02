# SPDX-License-Identifier: LicenseRef-MITNC-1.1
"""Source-only FC video integration. Never builds or writes device images."""
from pathlib import Path
import importlib.util, shutil, hashlib, subprocess as sp, sys, json
HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[2]
S = '58fbb28c3de8e10b79753f79461ecf30169f9f17'
def once(s, a, b):
    if s.count(a) != 1:
        raise ValueError('unexpected FC video source: ' + a[:100])
    return s.replace(a,b)
def modify(p, a, b):
    p.write_text(once(p.read_text(), a, b))
def stage_fc(system: Path, out: Path):
    system, out = system.resolve(), out.resolve()
    if sp.check_output(['git','-C',system,'rev-parse','HEAD^{commit}']).decode().strip()!=S:
        raise ValueError('wrong S130 revision')
    if sp.check_output(['git','-C',system,'status','--porcelain','--untracked-files=all']).strip():
        raise ValueError('dirty S130 input')
    if out.exists() or out.is_relative_to(ROOT) or out.is_relative_to(system):
        raise ValueError('new output outside roots required')
    spec=importlib.util.spec_from_file_location('tm120stage',HERE.parents[1]/'v120'/'stage.py')
    v120=importlib.util.module_from_spec(spec);spec.loader.exec_module(v120)
    v=v120.video(out)
    # Empty AVC/HEVC frame: retire only the submitted token and validated RAW
    # owner. Hidden VP9/AV1 still await their visible picture unless explicitly no-show.
    modify(v/'VideoSession.h', 'if (isVp9OrAv1 && rec && (rec->flags & stream::kFlagNoShow)) {',
        'if (rec && rec->phase == stream::Phase::Submitted && (!isVp9OrAv1 || (rec->flags & stream::kFlagNoShow))) {')
    modify(v/'VideoSession.h', '// Streaming non-LAST empty RAW without NOSHOW (iris_hfi_gen2_response.c:393-396): recycle buffer.',
        '// No completed submitted frame: recycle the RAW, without retiring another token.')
    # Wake after every IRQ clear, including status snapshots before firmware
    # posted its message; watchdog/storm masks and barriers remain intact.
    modify(v/'VideoIrq.h', '// A line asserted', '''// The clear can consume a message raised since status was read.
template<class Clear, class Wake> bool acknowledge(uint32_t status, uint32_t pending, Clear clear, Wake wake) {
  clear();
  wake();
  return (status & pending) != 0;
}

// A line asserted''')
    modify(v/'Sm8750Video.cpp', '''  wr32(q.clearVa, kClearXtensa2HostIntr);
  dsb();
  // A message raised again right after the clear asserts the line anew: handled, not spurious.
  const bool handled = status & kWrapperIntrA2hCpu;
  if (handled) {
    __atomic_fetch_add(&q.count, 1u, __ATOMIC_RELAXED);
    irisWake();
  } else {''','''  const bool handled = video_irq::acknowledge(status, kWrapperIntrA2hCpu, [&] {
    wr32(q.clearVa, kClearXtensa2HostIntr);
    dsb();
  }, irisWake);
  if (handled) {
    __atomic_fetch_add(&q.count, 1u, __ATOMIC_RELAXED);
  } else {''')
    # VT selector 4 signals reader-ready. A producer-only queue notification
    # will not notify again if data remains. Retain all existing caller,
    # snapshot, UUID, task and surface validation; publish queue only after map.
    p=v/'vt'/'Sm8750VideoVTParavirt.cpp'
    modify(p,'#include "Sm8750VideoVTContract.h"','#include "Sm8750VideoVTContract.h"\n#include "VtQueueNotice.h"')
    marker='class AppleVideoToolboxParavirtualizationUserClient : public IOUserClient {'
    modify(p,marker,'''class FcVideoVTQueue : public IOSharedDataQueue {
    OSDeclareDefaultStructors(FcVideoVTQueue)
    y700v130::QueueNotice notice;
public:
    bool add(const uint8_t *bytes, uint32_t size) {
        const bool sent = enqueue(const_cast<uint8_t *>(bytes), size);
        notice.sent(sent);
        return sent;
    }
    void announceRest() {
        notice.ready(peek(), [&] { sendDataAvailableNotification(); });
    }
};
OSDefineMetaClassAndStructors(FcVideoVTQueue, IOSharedDataQueue)

'''+marker)
    modify(p,'    IOSharedDataQueue *queue;','    FcVideoVTQueue *queue;')
    modify(p,'''        queue = IOSharedDataQueue::withCapacity(QueueBytes);
        if (!queue) { droidvm_vtpv_buffer_fail = 1; return kIOReturnNoMemory; }
        IOMemoryDescriptor *memory = queue->getMemoryDescriptor();
        queueMap = memory ? memory->createMappingInTask(owner, 0, kIOMapAnywhere) : nullptr;
        OSSafeReleaseNULL(memory);
        if (!queueMap) { droidvm_vtpv_buffer_fail = 2; return kIOReturnNoMemory; }''','''        auto *made = OSTypeAlloc(FcVideoVTQueue);
        if (!made || !made->initWithCapacity(QueueBytes)) {
            OSSafeReleaseNULL(made); droidvm_vtpv_buffer_fail = 1; return kIOReturnNoMemory;
        }
        IOMemoryDescriptor *memory = made->getMemoryDescriptor();
        queueMap = memory ? memory->createMappingInTask(owner, 0, kIOMapAnywhere) : nullptr;
        OSSafeReleaseNULL(memory);
        if (!queueMap) {
            OSSafeReleaseNULL(made); droidvm_vtpv_buffer_fail = 2; return kIOReturnNoMemory;
        }
        IOLockLock(sendLock);
        queue = made;
        IOLockUnlock(sendLock);''')
    modify(p,'self->queue->enqueue(const_cast<uint8_t *>(bytes), size)','self->queue->add(bytes, size)')
    modify(p,'''    case 4:
        result = kIOReturnSuccess;''','''    case 4:
        IOLockLock(sendLock);
        if (queue) queue->announceRest();
        IOLockUnlock(sendLock);
        result = kIOReturnSuccess;''')
    shutil.copyfile(HERE/'VtQueueNotice.h',v/'vt'/'VtQueueNotice.h')
    # Tests in this directory compile the actual staged driver HFI parser and
    # these two headers (not replicas).
    (out/'v130-peripheral-receipt.json').write_text(json.dumps({
        'system': S,'scope':'FC candidate video source, target NOT BUILT',
        'upstream_commits':['a71b10f5','17added6','d9c11147'],
        'files':{str(p.relative_to(out)):hashlib.sha256(p.read_bytes()).hexdigest()
                 for p in sorted(v.rglob('*')) if p.is_file()}},indent=2,sort_keys=True)+'\n')
    return v
