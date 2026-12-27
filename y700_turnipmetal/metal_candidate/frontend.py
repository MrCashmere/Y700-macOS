# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Exercise the driver's actual decision functions with no Metal device."""
from pathlib import Path
import subprocess as sp

HERE = Path(__file__).resolve().parent


def section(source, first, after):
    a = source.index(first)
    return source[a:source.index(after, a)]


def check(src, out, case):
    driver = src/'userland/metal/driver'
    if case == 'Depth':
        text = (driver/'RenderPass.mm').read_text()
        (out/'DepthFormat.inc').write_text(section(text, '    if (_depth.texture && _stencil.texture &&', '    if (descriptor.rasterizationRateMap)'))
        (out/'DepthResolve.inc').write_text(section(text, 'bool resolves(', 'bool stores(') +
                                           section(text, 'NSString *RenderPass::problemWithResolves()', '\n}\n') + '\n}\n')
    elif case == 'Arguments':
        text = (driver/'ArgumentBuffer.mm').read_text()
        for file, begin, end in [('Layout', 'namespace {', '@implementation AdrenoArgumentLayout'),
                                 ('Offsets', '- (NSUInteger)constantOffsetAtIndex:', '- (_MTLIndirectArgumentBufferLayout *)'),
                                 ('Read', '- (uint64_t)referenceAtIndex:', '- (void *)virtualAddressForBufferAtIndex:'),
                                 ('Writes', '- (void *)constantDataAtIndex:', '- (void)setBuffer:')]:
            (out/(file+'.inc')).write_text(section(text, begin, end))
    else:
        raise ValueError(case)
    sp.run(['/usr/bin/clang++', '-std=c++20', '-Werror', '-Wall', '-Wextra', '-O1', '-I', out,
            '-fobjc-arc', '-fsanitize=address,undefined', '-fno-sanitize-recover=all', HERE/(case+'.mm'),
            '-framework', 'Foundation', '-o', out/case], check=True)
    sp.run([out/case], check=True)
