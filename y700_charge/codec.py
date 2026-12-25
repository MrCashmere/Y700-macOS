# SPDX-License-Identifier: BSD-2-Clause-Patent
"""TB322FC only. Adapted from legion-y700-gen4-macos 63bb0b66, patch 05.
Keep our probe and dual-port handling. No generic battery property writes.
"""
from pathlib import Path


def once(s, old, new):
    if s.count(old) != 1:
        raise ValueError(f'Unexpected staged battery codec at {old!r}')
    return s.replace(old, new)


def add(w, base):
    header, body, wire = (w/name for name in ('BatteryBattmgr.h', 'BatteryBattmgr.c', 'BatteryWire.h'))
    h = once(header.read_text(), '#define PBM_OP_WLS_GET 0x34u', '''#define PBM_OP_WLS_GET 0x34u
#define PBM_OP_LENOVO_GET 0x60u
#define Y700_FCC_TAG 0x454c444eu
#define Y700_FW_TAG 0x454c4657u
#define Y700_FCC_CEILING 13000000u''')
    h = once(h, '    PbmPropFloatVoltage = 8,', '    PbmPropBattChgCtrlEn = 24,\n    PbmPropFloatVoltage = 8,')
    h = once(h, '    PbmWlsOnline,', '''    PbmChgCtrlEn, PbmChgCtrlStart, PbmChgCtrlEnd,
    PbmLenovoChgEn, PbmLenovoBpNormal, PbmLenovoBpEu,
    PbmWlsOnline,''')
    h = once(h, '} PbmState;', '''    uint32_t optional_errors, y700_original;
    uint8_t y700_control, y700_clear;
} PbmState;''')
    header.write_text(h)
    c = once(body.read_text(), '#define F_SLOW 1u', '#define F_OPTIONAL 8u\n#define F_SLOW 1u')
    c = once(c, '    [PbmWlsOnline] =', '''    [PbmChgCtrlEn] = {PBM_OP_BATTERY_GET, 24, 24, F_SLOW | F_OPTIONAL},
    [PbmChgCtrlStart] = {PBM_OP_BATTERY_GET, 25, 25, F_SLOW | F_OPTIONAL},
    [PbmChgCtrlEnd] = {PBM_OP_BATTERY_GET, 26, 26, F_SLOW | F_OPTIONAL},
    [PbmLenovoChgEn] = {PBM_OP_LENOVO_GET, 28, 28, F_SLOW | F_OPTIONAL},
    [PbmLenovoBpNormal] = {PBM_OP_LENOVO_GET, 29, 29, F_SLOW | F_OPTIONAL},
    [PbmLenovoBpEu] = {PBM_OP_LENOVO_GET, 30, 30, F_SLOW | F_OPTIONAL},
    [PbmWlsOnline] =''')
    # Read health in each sample. An unsupported probe does not invalidate the gauge.
    c = once(c, '[PbmHealth] = {PBM_OP_BATTERY_GET, 1, 1, F_SLOW}', '[PbmHealth] = {PBM_OP_BATTERY_GET, 1, 1, 0}')
    c = once(c, '        b->errors++;', '''        if (kFields[b->cursor].flags & F_OPTIONAL) b->optional_errors++;
        else b->errors++;''')
    c = once(c, '    b->last_timeout = b->cursor;', '''    b->last_timeout = b->cursor;
    if (kFields[b->cursor].flags & F_OPTIONAL) b->optional_errors++;''')
    # Reuse the existing serializer and completion counter, not its generic allow list.
    original = (Path(base)/'protocol/BatteryBattmgr.c').read_text()
    def section(source, start, end):
        i = source.index(start)
        return source[i:source.index(end, i+len(start))]
    c = once(c, section(c, 'int pagani_bm_set(', 'int pagani_bm_busy('), '''_Static_assert(PbmFields <= 64, "PBM validity mask overflow");
static int y700_allowed(const PbmState *b, const PbmSet *s)
{
    if (!b->y700_control || b->y700_original != Y700_FCC_CEILING || s->opcode != PBM_OP_BATTERY_SET) return 0;
    if (s->tag == Y700_FCC_TAG && s->property == PbmPropChargeControlLimit)
        return s->value == 0 || s->value == b->y700_original;
    return b->y700_clear && s->tag == Y700_FW_TAG && s->property == PbmPropBattChgCtrlEn &&
           s->value == 0 && pagani_bm_has(b,PbmChgCtrlEn) && b->value[PbmChgCtrlEn] == 1;
}
int pagani_bm_set(PbmState *b, uint32_t opcode, uint32_t property, uint32_t value, uint32_t tag)
{
    const PbmSet s = {opcode, property, value, tag};
    if (!y700_allowed(b, &s)) {b->sets_dropped++; return -2;}
    if (pagani_bm_busy(b) || b->queued) return -1;
    b->queue[0] = s;
    b->queued = 1;
    return 0;
}

''')
    queued = section(original, '    if (b->queued) {', '    if (b->cursor == NO_CYCLE')
    queued = once(queued, '        b->flight = b->queue[0];', '''        const int allowed = b->queued == 1 && y700_allowed(b, &b->queue[0]);
        b->y700_clear = 0;
        if (!allowed) {b->sets_dropped++; b->queued = 0; return 0;}
        b->flight = b->queue[0];''')
    c = once(c, section(c, '    /* No firmware property writes', '    if (b->cursor == NO_CYCLE'), queued)
    c = once(c, 'void pagani_bm_timeout(', section(original, 'static void set_finished(', 'void pagani_bm_timeout(') +
             'void pagani_bm_timeout(')
    c = once(c, '    if (b->cursor == NO_CYCLE || !b->in_flight) return;',
             section(original, '    if (b->set_in_flight) {', '    if (b->cursor == NO_CYCLE') +
             '    if (b->cursor == NO_CYCLE || !b->in_flight) return;')
    c = once(c, '    if (b->cursor >= PbmFields || !b->in_flight || length != PBM_REQUEST_BYTES ||', '''    if (opcode == PBM_OP_BATTERY_SET) {
        if (!b->set_in_flight || length != PBM_REQUEST_BYTES || pbat_le32(data+4) != PBM_TYPE_REQUEST ||
            opcode != b->flight.opcode || pbat_le32(data+12) != b->flight.property) {
            b->ignored++;
            return PbmIgnored;
        }
        set_finished(b, (int32_t)pbat_le32(data+20));
        pagani_bm_refresh(b, b->last_set.property == PbmPropBattChgCtrlEn);
        return PbmSetDone;
    }
    if (b->cursor >= PbmFields || !b->in_flight || length != PBM_REQUEST_BYTES ||''')
    body.write_text(c)
    wire.write_text(once(wire.read_text(), 'op == PBM_OP_WLS_GET)', '''op == PBM_OP_WLS_GET || op == PBM_OP_LENOVO_GET)
                return pagani_bm_receive(state, data, length);
            if (op == PBM_OP_BATTERY_SET && state->set_in_flight && pbat_le32(data+12) == state->flight.property)'''))
