# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""FC reusable Metal4 range/ownership policy installed into the actual pinned driver."""
import shutil
from pathlib import Path
import subprocess as sp

HERE = Path(__file__).resolve().parent


def edit(text, old, new):
    if text.count(old) != 1:
        raise ValueError('unexpected fixed Metal4 runtime site: '+old[:70])
    return text.replace(old, new)


def stage(t):
    d = t/'driver/metal4'
    shutil.copyfile(HERE/'MetalRange.h',d/'MetalRange.h')
    pool = d/'TextureViewPool.mm'
    text = edit(pool.read_text(), '#include <map>', '#include "MetalRange.h"\n#include <map>')
    # Original per-view writer keeps all existing descriptor and level
    # transitions; callers now share one lock for an entire copy transaction.
    text = edit(text, '- (MTLResourceID)place:(adreno::TextureSlots)slots levels:(uint8_t)levels at:(NSUInteger)index',
                '- (MTLResourceID)placeLocked:(adreno::TextureSlots)slots levels:(uint8_t)levels at:(NSUInteger)index')
    text = edit(text, '    std::lock_guard held(lock);\n    View &view = _views[index];', '    View &view = _views[index];')
    marker = '- (MTLResourceID)place:(nullable AdrenoTexture *)texture'
    text = edit(text, marker, '''- (MTLResourceID)place:(adreno::TextureSlots)slots levels:(uint8_t)levels at:(NSUInteger)index __attribute__((objc_direct)) {
    std::lock_guard held(lock);
    return [self placeLocked:slots levels:levels at:index];
}

'''+marker)
    begin = text.index('    AdrenoTextureViewPool *source = (AdrenoTextureViewPool *)sourcePool;')
    end = text.index('\n}',begin)
    text = text[:begin] + '''    AdrenoTextureViewPool *source = (AdrenoTextureViewPool *)sourcePool;
    std::lock_guard held(lock);
    if (!source || source->_owner != _owner) {
        logRefusal(@"a view pool belonging to a different device");
        return {};
    }
    if (!y700::metal4::copyViews(source->_views.size(), _views.size(), range.location, index,
                               range.length, source == self, [&](size_t from, size_t to) {
        [self placeLocked:{source->_first + uint32_t(from), source.apart}
                    levels:source->_views[from].levels at:to];
    })) {
        logRefusal(@"a copy beyond the end of a view pool");
        return {};
    }
    if (!range.length) return {};
    return {shader::textureID(_first + uint32_t(index), self.apart)};''' + text[end:]
    pool.write_text(text)
    c = d/'CounterHeap.mm'
    text = edit(c.read_text(), '#include <algorithm>', '#include "MetalRange.h"\n#include <algorithm>')
    text = edit(text, 'range.location <= _count && range.length <= _count - range.location',
                'y700::metal4::contains(_count, range.location, range.length)')
    text = edit(text, '    if (![self has:range]) return nil;', '    if (![self has:range]) return nil;\n    if (!range.length) return [NSData data];')
    text = edit(text, '- (void)invalidateCounterRange:(NSRange)range {', '''- (void)invalidateCounterRange:(NSRange)range {
    if (![self has:range]) { logRefusal(@"a counter range beyond its heap"); return; }
    if (!range.length) return;''')
    text = edit(text, '    if (!range.length) return;\n    recording.upkeep.retain(_entries);',
                '    if (![self has:range]) { recording.fail(@"a counter range beyond its heap"); return; }\n    if (!range.length) return;\n    recording.upkeep.retain(_entries);')
    c.write_text(text)
    for name in ('CommandBuffer4.mm','ComputeEncoder4.mm','RenderEncoder4.mm'):
        p = d/name
        text = edit(p.read_text(), 'atIndex:(NSUInteger)index {\n    AdrenoCounterHeap *heap = (AdrenoCounterHeap *)counterHeap;',
                    'atIndex:(NSUInteger)index {\n    AdrenoCounterHeap *heap = (AdrenoCounterHeap *)counterHeap;\n'
                    '    if (!heap || ![heap has:NSMakeRange(index, 1)]) return [self refuse:_cmd];')
        p.write_text(text)
    # Check both descriptor sizes and the actual StageArguments array extents.
    # This is the Metal 4 admission layer; leave Metal 3 callers unchanged.
    args = t/'driver/Arguments.h'
    body = edit(args.read_text(), 'class StageArguments {\npublic:', '''class StageArguments {
public:
    enum : size_t { bufferCapacity=31, textureCapacity=128, samplerCapacity=16 };''')
    for array, ceiling in (('_buffers[31]', 'bufferCapacity'), ('_textures[128]', 'textureCapacity'),
                           ('_samplers[16]', 'samplerCapacity')):
        body = edit(body, array+' = {};', array.split('[')[0]+'['+ceiling+'] = {};')
    args.write_text(body)
    tab = d/'ArgumentTable.mm'
    body = edit(tab.read_text(), '#import "ArgumentTable.h"', '#import "ArgumentTable.h"\n#include "MetalRange.h"')
    body = edit(body, '    NSUInteger _bufferCount;', '    y700::metal4::Bindings _limits;')
    body = edit(body, '    if (!(self = [super initWithDescriptor:descriptor device:device])) return nil;', '''    const y700::metal4::Bindings limits{descriptor.maxBufferBindCount, descriptor.maxTextureBindCount,
                                       descriptor.maxSamplerStateBindCount};
    if (!descriptor || !limits.fits(StageArguments::bufferCapacity, StageArguments::textureCapacity,
                                    StageArguments::samplerCapacity)) return nil;
    if (!(self = [super initWithDescriptor:descriptor device:device])) return nil;''')
    body = edit(body, '    _bufferCount = descriptor.maxBufferBindCount;', '    _limits = limits;')
    for marker, kind in [('    _arguments.setAddress(address, UINT32_MAX, index, stride);','buffer'),
                         ('    AdrenoTexture *special = [_device specialTextureAt:texture];','texture')]:
        body = edit(body, marker, '    if (!_limits.'+kind+'(index)) { logRefusal(@"a '+kind+' outside the argument table"); return; }\n'+marker)
    marker='_arguments.setSampler(uint32_t(sampler._impl), index);'
    body = edit(body, marker, 'if (!_limits.sampler(index)) { logRefusal(@"a sampler outside the argument table"); return; } '+marker)
    body = edit(body, 'return _bufferCount;', 'return _limits.buffers;')
    body = edit(body, 'i < _bufferCount ?', '_limits.buffer(i) ?')
    tab.write_text(body)
    import graphics101
    graphics101_units = graphics101.stage(t)
    return graphics101_units+[args,tab]+[d/n for n in ('MetalRange.h','TextureViewPool.mm','CounterHeap.mm',
                         'CommandBuffer4.mm','ComputeEncoder4.mm','RenderEncoder4.mm')]


def exercise(t,out,cxx):
    test=out/'metal4-range'
    sp.run([cxx,'-std=c++20','-O2','-Wall','-Wextra','-Werror','-fsanitize=address,undefined',
            '-fno-sanitize-recover=all','-I',t/'driver/metal4',HERE/'metal4-range.cpp','-o',test],check=True)
    sp.run([test],check=True)
    from metal4_binding_replay import replay
    replay(t, out, cxx)
    import metal4_descriptor_replay
    metal4_descriptor_replay.exercise(t,out,cxx)
    from graphics101 import replay as graphics_replay
    graphics_replay.exercise(t, out, cxx)
