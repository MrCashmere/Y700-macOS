# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Host slices of the staged bridge and the ordinary and dock workers."""
from display import GOP, HERE, ROOT, once
import os
import subprocess as sp


def interrupt(fixture):
    # Arm after Pair::idle(), while the first write is waiting for the FSA.
    fixture['STUBS'] = once(fixture['STUBS'], 'extern "C" int y700_dp_current() { return connected; }', '''
static int loseOnPair, atWrite;
static bool loseAtEnable;
extern "C" int y700_dp_current() {
    if (atWrite) {
        if (atWrite==1) ++startEpoch;
        else connected=false;
        atWrite=0;
    }
    return connected;
}''')
    mmio = once(fixture['MMIO'], '    return reg(off);',
        '''    if (off==kIntf0+kIntfDataHctl && loseOnPair) {atWrite=loseOnPair; loseOnPair=0;}
    return reg(off);''')
    mmio = '''unsigned flushWrites, mmioReads;
uint32_t failOnce = UINT32_MAX, heldFlush = 0;
''' + once(mmio, 'uint32_t mmioRd(uint32_t off) {', 'uint32_t mmioRd(uint32_t off) {\n    ++mmioReads;')
    fixture['MMIO'] = once(mmio, '    ++writes;', '''    ++writes;
    if (loseAtEnable && off==kIntf0+kIntfEn && v) {atWrite=1; loseAtEnable=false;}
    if (off==failOnce) { failOnce=UINT32_MAX; return; }
    if (off==kCtl1+kCtlFlush) {
        ++flushWrites;
        if (heldFlush) { reg(off)=heldFlush; return; }
    }''')


def bridge(work, dp):
    owner = (HERE/'DpMemory.inc').read_text()
    (work/'StopWindows.inc').write_text(owner[owner.index('extern "C" bool y700_dp_windows_retire()'):])
    dock = (ROOT/'y700_dp/LiveDock.h').read_text()
    (work/'AudioGate.inc').write_text(dock[dock.index('    bool accessible('):dock.index('    bool current(')])
    body = (dp/'Sm8750DpBridge.cpp').read_text()
    clock = (dp/'DockRegisters.inc').read_text()
    start = body.index('\n}', body.index('bool DpBridge::dscHealthy()'))+2
    guarded = body[start:body.index('    if (!fMapped || !fDp) {', start)]
    power = body[body.index('void DpBridge::powerDown()'):body.index('        if (fQmpComConfigured && fQmpPowered)')]
    disconnect = body[body.index('void DpBridge::reconcile('):]
    send = body[body.index('    live("stream-send");'):body.index('    fWidth = timed.hActive;')]
    constant, = [line for line in body.splitlines() if line.startswith('constexpr uint32_t kLinkStateSendVideo =')]
    (work/'SendVideo.inc').write_text('static '+constant+'\nbool send(bool compressed=false) {\n'+send+'return true;\n}\n')
    disconnect = disconnect[disconnect.index('    if (!havePort'):disconnect.index('    const auto plan =')]
    (work/'StopBridge.inc').write_text(
        (clock[clock.index('bool DpBridge::displayReady()'):clock.index('uint32_t DpBridge::dockRead(')] +
         guarded + '    ++shutdown;\n    fStreamOn = fLinkUp = false;\n}\n' +
         power + '        ++gates;\n    }\n}\n').replace('DpBridge::','') +
        'void unplug() {\n    constexpr bool havePort=false;\n    sm8750dp::PortState port{};\n' +
        disconnect + '}\n')


def mode_queries(head, work, gop, service):
    """Connect the generated GOP to the same worker and live port producer as the drain tests."""
    def part(first, last):
        start = gop.index(first)
        return gop[start:gop.index(last, start)]

    # Include any overrides after the setter. Without them the mock Legacy base answers.
    code = part('    IOReturn set_digital_out_mode(', '    IOReturn get_dot_pitch(').split('\n', 1)[1]
    code += part('    void releaseBands();', '\n};').split(';', 1)[1] + '\n'
    code += part('    bool externalDoubleActive() const', '    const char *logTag()')
    code += part('bool NativeGopDisplay::externalIdle()', '// AppleParavirtDisplay::clean_queue_gated:')
    code += part('IOReturn NativeGopDisplay::get_timing_attributes_gated(', '// AppleParavirtDisplay: dots per inch')
    code += part('bool NativeGopDisplay::createDisplayAttributes()', '    uint32_t width = static_cast<uint32_t>(fVideo.v_width)')
    code += '    return !fail && set_digital_out_mode(kColorID, fCatalog.activeId) == kIOReturnSuccess;\n}\n'
    (work/'ModeGop.inc').write_text(code.replace('NativeGopDisplay::', ''))
    catalog = '    bool catalog(erhaidpext::Catalog &out) {'
    head = once(head, catalog, '    sm8750dp::DpExternalModes trained{};\n' + catalog + '''
        if (trained.count) return running && y700dp::catalog(out,trained,timingId());''')
    start = service.index('\n', service.index('    IOReturn callPlatformFunction('))
    rpc = service[start:service.index('        const bool flip=name', start)]
    head = once(head, '    int poll(bool present=true) {', '''
    int callPlatformFunction(const char *key, bool wait, void *a, void *b, void *c, void *d) {
        assert(!wait);
        (void)c; (void)d;
        struct Symbol {
            const char *key;
            bool isEqualTo(const char *s) const { return !strcmp(key,s); }
        } symbol{key};
        auto *name=&symbol;
        enum { kIOReturnSuccess, kIOReturnBusy, kIOReturnNotReady, kIOReturnBadArgument };
''' + rpc + '''
        assert(false);
    }
    int poll(bool present=true) {''')
    head = once(head, 'int main(int argc,char **argv) {', '#include "test_dp_modes.inc"\nint main(int argc,char **argv) {')
    return head + '\n    if (!strcmp(argv[1], "query")) return testModes(dp,pan);\n'


def workers(stage, dp, flags):
    """Use the same service boundaries as y700_dp/test_worker.sh."""
    # build.sh publishes every *.o in the staging root as a kernel object.
    kernel_objects = set(stage.glob('*.o'))
    work = stage/'stop-host'
    work.mkdir()
    src = (dp/'Sm8750Dp.cpp').read_text()
    fixture = (ROOT/'y700_dp/test_worker.cpp').read_text()
    loop = src[src.index('    IOLock *lock ='):src.index('public:')]
    if os.environ.get('Y700_TM03'):
        commit = '            if (current && detached) {'
        loop = once(loop, commit, commit+'\n                if (beforeCommit) notifyLow(beforeCommit);')
        release = '            IOLockUnlock(s->lock);\n            IOLockUnlock(s->scanLock);'
        loop = once(loop, release, '''            IOLockUnlock(s->lock);
#ifdef Y700_DOCK_SLEEP
            if (atUnlock) {
                notifyLow(atUnlock);
                assert(s->pending);
                accepted=true;
            }
#endif
            IOLockUnlock(s->scanLock);''')
    (work/'service.inc').write_text(once(loop, 'for (;;) {', 'for (int pass=0;pass<1;++pass) {'))
    (work/'framebuffer.inc').write_text(src[src.index('// Poll and copy a coherent table'):
                                           src.index('        }\n        if (name && name->isEqualTo("Sm8750DpTiming"))')])
    power = src[src.index('    IOReturn setPowerState('):src.index('    using IOService::callPlatformFunction;')]
    (work/'power.inc').write_text(once(power, ') override {', ') {'))
    head = fixture[:fixture.index('    void power(bool dark)')]+'};\n'
    head = once(head, 'static const uint8_t *duringTrain;', '''static const uint8_t *duringTrain,*duringStop,*duringPrepare,*duringFsa,*afterSnapshot;
static unsigned fsaCall;
void notifyLow(const uint8_t *&p) {
    const auto *event=p; p=nullptr;
    assert(event && sm8750_port_publish(event,32)==2);
}
int observedLease() {
    const int ok=y700_dp_current();
    if (duringFsa && !--fsaCall) notifyLow(duringFsa);
    return ok;
}
#define y700_dp_current() observedLease()''')
    head = once(head, '        running=start && !fail;', '        if (!start && duringStop) notifyLow(duringStop);\n        running=start && !fail;')
    head = once(head, 'unsigned activations() {return starts;}',
                'unsigned activations() {if (afterSnapshot) notifyLow(afterSnapshot); return starts;}')
    head = once(head, 'namespace qhd8 {static constexpr sm8750dp::DpExternalTiming target{};}',
                '#include "Transport.h"')
    head = once(head, 'bool stopPending() {return false;}',
                'bool stopping=false;\n    bool stopPending() {return stopping;}')
    head = once(head, '            duringTrain=nullptr;', '            duringTrain=nullptr;\n            stopping=true;')
    head = once(head, 'bool retryable() {return true;}', '''bool retry=true, delayFailure=false;
    bool retryable() {return retry;}
    unsigned chosen=0, order[16]={};''')
    head = once(head, 'void choose(erhaidpext::Timing,bool) {}',
                'void choose(erhaidpext::Timing t,bool) {chosen=t.id;}')
    head = once(head, '        running=start && !fail;', '''        if (start) {
            assert(starts<=16);
            order[starts-1]=chosen;
            if (fail && delayFailure) stopping=true;
        }
        running=start && !fail;''')
    head = once(head, 'return erhaidpext::kDefaultTimingId;', 'return chosen ? chosen : erhaidpext::kDefaultTimingId;')
    head = once(head, 'out.count=1; out.activeId=timingId();', '''out.count=2; out.activeId=timingId();
        out.items[1]=y700dp::entry(qhd8::target,1001);''')
    head = once(head, 'bool prepare(const sm8750dp::PortState &p) {return open(p);}',
                '''bool failPrepare=false;
    bool prepare(const sm8750dp::PortState &p) {
        if (duringPrepare) notifyLow(duringPrepare);
        return !failPrepare && bridge.sameConnection() && open(p);
    }''')
    head = once(head, '    bool open(const sm8750dp::PortState &p) {', '''    bool failOpen=false, closeBlocked=false;
    unsigned opens=0;
    bool open(const sm8750dp::PortState &p) {
        ++opens;
        if (failOpen) {closeBlocked=true; return false;}''')
    head = once(head, '    bool close() {', '    bool close() {\n        if (closeBlocked) return false;')
    head += fixture[fixture.index('static bool omitCallback;'):fixture.index('static void first(')]
    head += 'static void first(void *,const Sm8750PortEvent *) {}\n'
    head += fixture[fixture.index('int main() {'):fixture.index('    const auto old=loans.available();')]
    head = once(head, 'int main() {', 'int main(int argc,char **argv) {\n    assert(argc==2);')
    if os.environ.get('Y700_TM03'):
        head = mode_queries(head, stage, (stage/GOP).read_text(), src)
        idle = (HERE/'DockIdle.inc').read_text()
        decision = idle[:idle.index('static void dockKick()')] + idle[idle.index('static bool wantDockIdle()'):
                                                                   idle.index('// Only the existing power worker')]
        head = '''#define Y700_IDLE_TEST 1
#ifdef Y700_DOCK_SLEEP
#include "PanReconnect.h"
#include "DockRoute.h"
#include "DockInputs.inc"
using IOPMDriverAssertionID=uint64_t;
''' + decision + '''
static const unsigned char *atUnlock, *beforeCommit;
static bool accepted;
static unsigned releases, late;
#endif
'''+head
        head = once(head, 'guard=value;', '''{
#ifdef Y700_DOCK_SLEEP
            assert(value || !accepted);
#endif
            guard=value;
        }''')
        head = once(head, 'worker(this,0);', '''worker(this,0);
#ifdef Y700_DOCK_SLEEP
        assert(guard == bool(y700_dock_users() & DockDisplay));
#endif
''')
    (work/'drain.cpp').write_text(head+'#include "test_drain.inc"\n}\n')
    events = work/'events.o'
    port, = (ROOT/'y700-macos/drivers/soc/power').glob('*/PortEvents.h')
    sp.run([os.environ.get('Y700_HOST_CC','/usr/bin/clang'), '-std=c11', '-O1', '-Wall', '-Wextra', '-Werror',
            '-fsanitize=address,undefined', '-fno-sanitize-recover=all', '-I', ROOT/'y700-macos/drivers/common/include',
            '-I', port.parent, '-c', ROOT/'y700_dual/Y700Events.c', '-o', events], check=True)
    for variant in ([], ['-DY700_DOCK_SLEEP']):
        sp.run([os.environ.get('Y700_HOST_CXX','/usr/bin/clang++'), *flags, '-Wall', '-Wextra', '-Werror', *variant, '-DPORT_MODEL', '-I', ROOT/'y700_dual',
                '-I', port.parent, work/'drain.cpp', ROOT/'y700_peripherals/ports.cpp',
                events, '-o', work/'drain'], check=True)
        guard = (['guard-producer','guard-hub','guard-usb','guard-conflict','guard-commit',
                  'guard-missed','guard-reset','guard-epoch','guard-rise'] if variant and os.environ.get('Y700_TM03') else [])
        query = ['query'] if os.environ.get('Y700_TM03') else []
        for case in (*query,*guard,'irq','mode','obsolete','fallback','retry','terminal','report','wake','ack-event','close','exhaust',
                     'mute','revoke','revoke-high','low-high','low-fail','train-low','stop-low','drain-low',
                     'prepare-low', *(['panel'] if variant else [])):
            sp.run([work/'drain', case], check=True, timeout=30)
    assert set(stage.glob('*.o')) == kernel_objects
