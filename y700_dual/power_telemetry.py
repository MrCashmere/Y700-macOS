# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Stage a read-only Y700 battery codec and IOPMPowerSource in a temporary tree."""
import json
from pathlib import Path
import shutil

here=Path(__file__).resolve().parent
power=here.parent/'y700-macos/drivers/soc/power'

def once(text,old,new):
    if text.count(old)!=1:
        raise ValueError(f'unexpected power baseline for {old!r}')
    return text.replace(old,new)

def span(text,start,end,replacement):
    left=text.index(start)
    right=text.index(end,left)
    return text[:left]+replacement+text[right:]

def prepare(w:Path):
    w=Path(w)
    w.mkdir(parents=True,exist_ok=True)
    proto=power/'protocol'
    h=(proto/'BatteryBattmgr.h').read_text()
    h=once(h,'#define PBM_OP_USB_SET 0x33u','#define PBM_OP_USB_SET 0x33u\n#define PBM_OP_WLS_GET 0x34u')
    h=once(h,'    PbmFields\n','    PbmWlsOnline, PbmWlsVoltage, PbmWlsCurrent, PbmWlsCurrentMax,\n    PbmFields\n')
    c=(proto/'BatteryBattmgr.c').read_text()
    c=once(c,'    [PbmUsbPpsMax] = {PBM_OP_USB_GET, 36, NA, F_LAYOUT},','''    [PbmUsbPpsMax] = {PBM_OP_USB_GET, 36, NA, F_LAYOUT},
    [PbmWlsOnline] = {PBM_OP_WLS_GET, 0, 0, 0},
    [PbmWlsVoltage] = {PBM_OP_WLS_GET, 1, 1, 0},
    [PbmWlsCurrent] = {PBM_OP_WLS_GET, 3, 3, 0},
    [PbmWlsCurrentMax] = {PBM_OP_WLS_GET, 4, 4, 0},''')
    # Keep the original temperature probes. Vendor property numbers are not
    # valid commands on this firmware even if the gauge layout resembles OPLUS.
    c=once(c,'    const unsigned flags = kFields[field].flags;', '''    if (kFields[field].qti == NA || field == PbmUsbRealType) return 0;
    const unsigned flags = kFields[field].flags;''')
    c=span(c,'static int set_allowed(', 'int pagani_bm_busy(','''int pagani_bm_set(PbmState *b, uint32_t opcode, uint32_t property, uint32_t value, uint32_t tag)
{
    (void)opcode; (void)property; (void)value; (void)tag;
    b->sets_dropped++;
    return -2;
}

''')
    c=span(c,'    if (b->queued) {','    if (b->cursor == NO_CYCLE', '''    /* No firmware property writes, including a leftover queue. */
    b->queued = 0;
''')
    c=span(c,'static void set_finished(', 'void pagani_bm_timeout(', '')
    c=span(c,'    if (b->set_in_flight) {','    if (b->cursor == NO_CYCLE','')
    c=span(c,'    if (opcode == PBM_OP_BATTERY_SET','    const uint32_t property =', '''    if (b->cursor >= PbmFields || !b->in_flight || length != PBM_REQUEST_BYTES ||
        pbat_le32(data+4) != PBM_TYPE_REQUEST) {b->ignored++; return PbmIgnored;}
''')
    # WLS is the last (optional) group. A missing service consumes at most
    # one pending-request deadline. Drop readings from a previous attachment
    # before using this group's online bit, including on a failed response.
    c=once(c,'    b->cursor++;','''    if (b->cursor == PbmWlsOnline)
        b->valid &= ~(pagani_bm_bit(PbmWlsVoltage) | pagani_bm_bit(PbmWlsCurrent) |
                      pagani_bm_bit(PbmWlsCurrentMax));
    if (b->cursor >= PbmWlsOnline && (!pagani_bm_has(b,b->cursor) ||
        b->value[PbmWlsOnline] != 1)) {
        b->cursor = PbmFields;
        return;
    }
    b->cursor++;''')
    wire=(power/'BatteryWire.h').read_text()
    wire=once(wire,'    state->layout = PbmLayoutOplus;\n','')
    wire=span(wire,'            if (op == PBM_OP_BATTERY_GET','        }\n    }\n    ++state->ignored;', '''            if (op == PBM_OP_BATTERY_GET || op == PBM_OP_USB_GET || op == PBM_OP_WLS_GET)
                return pagani_bm_receive(state, data, length);
''')
    m=(power/'PowerSourceMap.h').read_text()
    m=once(m,'#include "PowerValues.h"', '#include "Y700Supply.h"')
    m=span(m,'inline AdapterKind classifyAdapter(', 'inline const char *adapterDescription(', '')
    m=span(m,'    p.online = view.modelKnown','    p.toEmpty =', '''    p.valid = p.valid && v[PbmCapacity]>=0 && v[PbmCapacity]<=10000 &&
              v[PbmCurrent]!=INT32_MIN && v[PbmChargeCounter]>=0;
    const auto input=y700Input(b,c,now);
    y700MapInput(p,input,b,c);
    p.amperageMa = int(-int64_t(v[PbmCurrent]) / 1000);
    p.full = p.online && (v[PbmStatus]==4 || p.percent>=100);
    p.charging = p.online && !p.full && view.enabled && !view.limitHeld &&
                 v[PbmStatus]==1 && p.amperageMa>0;
''')
    m=span(m,'    p.contractKnown = p.online','    p.batteryPowerMw =','''    if(p.online) p.description=adapterDescription(p.adapterKind);
''')
    impl=(power/'PowerSource.cpp').read_text()
    impl=span(impl,'        setExternalChargeCapable(', '        setIsCharging(charging);','''        setExternalChargeCapable(online && (p.systemCurrentInMa || p.ma || charging));
        number("Y700InputPort",erhaipower::y700Input(b,c,now).port);
''')
    impl=once(impl,'"oplus-battmgr"','"Y700-battmgr"')
    impl=once(impl,'"OnePlus"','"Lenovo"')
    impl=once(impl,'        property("TelemetryValid", kOSBooleanFalse);','''        property("TelemetryValid", kOSBooleanFalse);
        setExternalConnected(false);
        setExternalChargeCapable(false);
        setIsCharging(false);
        property("AppleRawExternalConnected", kOSBooleanFalse);
        property("FullyCharged", kOSBooleanFalse);
        number("Y700InputPort",0);
        reserveState={};''')
    impl=once(impl,'PbmChargeCounter, PbmDesign, PbmFull, PbmUsbOnline};','PbmChargeCounter, PbmDesign, PbmFull};')
    impl=once(impl,'if (!pagani_bm_has(&b, field)) return false;', 'if (!pagani_bm_has(&b, field)) { invalidate(); return false; }')
    impl=once(impl,'if (!mapPower(b, c, view, now).valid) return false;', 'if (!mapPower(b, c, view, now).valid) { invalidate(); return false; }')
    files={'BatteryBattmgr.c':c,'BatteryBattmgr.h':h,'BatteryWire.h':wire,'PowerSource.cpp':impl,
           'PowerSource.h':(power/'PowerSource.h').read_text(),'PowerSourceMap.h':m,
           'Y700Supply.h':(here/'Y700Supply.h').read_text()}
    for name,value in files.items():
        with (w/name).open('x') as stream:
            stream.write(value)


def direct(w):
    """Extend only the staged, read-only I power source. Keep PBM and negotiated ratings intact."""
    # The two direct-telemetry objects are rebuilt together. Carry the worker's
    # wake flag in the internal view rather than adding a new kext export.
    values = once((power/'PowerValues.h').read_text(), '};\n// How the source is classified',
                  '    bool afterWake = false;\n};\n// How the source is classified')
    with (w/'PowerValues.h').open('x') as stream:
        stream.write(values)
    h = w/'Y700Supply.h'
    (w/'Y700DirectPower.h').write_bytes((here/'Y700DirectPower.h').read_bytes())
    h.write_text(once(h.read_text(), '#pragma once', '#pragma once\n#define Y700_DIRECT_TELEMETRY 1'))
    mapper = w/'PowerSourceMap.h'
    mapped = once(mapper.read_text(), 'y700Input(b,c,now)', 'y700Input(b,c,now,view)')
    mapper.write_text(span(mapped, '    p.charging =', '    p.toEmpty =',
                           '    p.charging = p.online && !p.full && y700ChargeActive(b,view);\n'))
    source = w/'PowerSource.cpp'
    text = once(source.read_text(), 'y700Input(b,c,now)', 'y700Input(b,c,now,view)')
    # Upstream 1675322. A suspended interval is no evidence that the same
    # weak adapter continued to discharge this pack. Do not synthesize a
    # detach, suppress offline emergencies or modify any charger policy.
    marker = '        const auto r = erhaipower::reserve(reserveState, p, now);'
    text = once(text, marker, '        if (view.afterWake) reserveState = {};\n' + marker)
    text = once(text, 'setBatteryInstalled(v[PbmPresent] != 0);', 'setBatteryInstalled(v[PbmPresent] == 1);')
    text = once(text, 'OSDictionary *telemetry = OSDictionary::withCapacity(5);',
                'OSDictionary *telemetry = OSDictionary::withCapacity(6);')
    marker = '            telemetryNumber(telemetry, "BatteryPower", p.batteryPowerMw);'
    source.write_text(once(text, marker, marker+'''
            if (const auto estimate = erhaipower::y700EstimatedInput(p))
                telemetryNumber(telemetry, "Y700EstimatedInputMw", (int64_t)estimate);'''))


def install(w, k):
    from board import kernel
    from energy import abi, out
    assert w.resolve() != (here.parents[1]/'work').resolve() and k.resolve() == w/'native-kexts'
    direct(w)
    includes = [w, here, power/'protocol', power, power/'Sm8750Power', power.parent/'dp']
    for stem in ('ErhaiPower', 'PowerSource'):
        obj = k/'ErhaiPower'/(stem+'.o')
        assert obj.resolve() == obj and obj.stat().st_nlink == 1
        before = abi(obj)
        kernel(w/(stem+'.cpp'), obj, includes)
        assert before == abi(obj)
        assert '_pagani_bm_set' not in out('llvm-nm', '-u', obj)
    print('PASS arm64e estimated input telemetry, no PBM setter references')


def bounded(w):
    """Stage after the I comparison, for either Y700 input mapper and both PBM layouts."""
    source = w/'PowerSource.cpp'
    assert source.resolve() == source and source.stat().st_nlink == 1
    text = once(source.read_text(), '#include "PowerSourceMap.h"', '#include "BatteryUpdates.h"')
    text = once(text, '    erhaipower::Reserve reserveState;', '''    erhaipower::Reserve reserveState;
    erhaipower::BatteryUpdates updates;
    bool announce = false;''')
    text = once(text, '        reported = r;', '''        announce = updates.due(b, view, p, reported, r, now, newPack);
        reported = r;''')
    text = once(text, '    void stale() {', '''    void notifyIfDue() { if (announce) updateStatus(); }
    void stale() {
        updates = {};''')
    for who in ('published', 'battery'):
        text = once(text, f'{who}->updateStatus();', f'{who}->notifyIfDue();')
    with (w/'BatteryUpdates.h').open('xb') as stream:
        stream.write((here/'BatteryUpdates.h').read_bytes())
    source.write_text(text)


def install_updates(w, k):
    """Replace only PowerSource in the already verified, disposable TM03 tree."""
    from board import kernel
    from energy import abi, out
    assert w.resolve() == w and w != (here.parents[1]/'work').resolve() and k.resolve() == w/'native-kexts'
    obj = k/'ErhaiPower/PowerSource.o'
    assert obj.resolve() == obj and obj.stat().st_nlink == 1
    assert json.loads((obj.parent/'objects.json').read_bytes()).count('/build/native-kexts/ErhaiPower/PowerSource.o') == 1
    bounded(w)
    candidate = w/'BatteryUpdates.o'
    assert not candidate.exists() and not candidate.is_symlink()
    shutil.copyfile(obj, candidate)
    kernel(w/'PowerSource.cpp', candidate, [w, here, power/'protocol', power, power/'Sm8750Power', power.parent/'dp'])
    assert abi(obj) == abi(candidate)
    assert '_pagani_bm_set' not in out('llvm-nm', '-u', candidate)
    candidate.replace(obj)
    print('PASS TM03 bounded battery publication and unchanged PowerSource ABI')


def host_fixture(w):
    """Count notifications delivered to the fake root domain, independently of updateStatus()."""
    dest = w/'host'
    shutil.copytree(power/'tests/power-source', dest)
    header = dest/'IOKit/IOService.h'
    text = once(header.read_text(), 'void receivePowerNotification(unsigned) {}',
                '''unsigned emergencies = 0, lastNotice = 0;
    void receivePowerNotification(unsigned flags) { lastNotice = flags; ++emergencies; }''')
    for setter, field in (('ExternalConnected', 'external'), ('AtWarnLevel', 'warn'), ('AtCriticalLevel', 'critical')):
        text = once(text, f'void set{setter}(bool) {{}}',
                    f'bool {field} = false; void set{setter}(bool value) {{ {field} = value; }}')
    header.write_text(text)
    return dest
