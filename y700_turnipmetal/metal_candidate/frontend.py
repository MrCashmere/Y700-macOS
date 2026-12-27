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
    elif case == 'Shared':
        text = (driver/'Device.mm').read_text()
        start = text.rindex('- (', 0, text.index('copyIOSurfaceSharedTextureProperties:'))
        (out/'Shared.inc').write_text(text[start:text.index('\n}\n', start)+3])
    elif case == 'TextureSlots':
        text = (driver/'Texture.mm').read_text()
        (out/'May.inc').write_text(next(line for line in text.splitlines() if line.startswith('bool may(')) + '\n')
        fb, = [line for line in text.splitlines() if line.startswith('- (BOOL)isFramebufferOnly')]
        (out/'Image.inc').write_text(section(text, '- (VkImageUsageFlags)imageUsage', '// LAYOUT places') +
                                    section(text, '- (bool)describe {', '- (VkImageView)attachmentViewOfLevel:') +
                                    section(text, '- (MTLTextureUsage)usage {', '- (MTLTextureSwizzleChannels)swizzle') +
                                    fb + '\n')
    elif case == 'StageKeys':
        abi = (driver.parent/'shader_abi.h').read_text()
        # This header only mentions Vulkan constants in comments.
        (out/'StageAbi.inc').write_text(abi.replace('#include <vulkan/vulkan_core.h>', ''))
        key = (driver/'Compiler.mm').read_text()
        pipe = (driver/'Pipeline.mm').read_text()
        (out/'StageKeys.inc').write_text(
            section(key, 'namespace {', 'shader::CompileKey compileKey(MTLComputePipelineDescriptor') +
            section(pipe, 'NSString *stageProblem(', '// Functions to call'))
        (out/'KeyCallbacks.inc').write_text(section(key, '- (void *)vertexFunctionKeyWith', '- (void *)fragmentFunctionKeyWith'))
    elif case == 'Dispatch':
        text = (driver/'ComputeEncoder.mm').read_text()
        limit, = [s for s in (driver.parent/'shader_abi.h').read_text().splitlines() if s.startswith('constexpr unsigned mostThreads =')]
        (out/'Limits.inc').write_text(limit+'\n')
        (out/'Dispatch.inc').write_text(section(text, '- (void)dispatchThreadgroups:(MTLSize)', '- (void)executeCommandsInBuffer:'))
        (out/'DispatchCheck.inc').write_text(section((driver/'Pipeline.h').read_text(), 'inline bool validThreadgroup(', '// What an encoder needs'))
    else:
        raise ValueError(case)
    sp.run(['/usr/bin/clang++', '-std=c++20', '-Werror', '-Wall', '-Wextra', '-O1', '-I', out, '-I', driver.parent,
            '-fobjc-arc', '-fsanitize=address,undefined', '-fno-sanitize-recover=all', HERE/(case+'.mm'),
            '-framework', 'Foundation', '-framework', 'IOSurface', '-framework', 'Metal', '-o', out/case], check=True)
    sp.run([out/case], check=True)
