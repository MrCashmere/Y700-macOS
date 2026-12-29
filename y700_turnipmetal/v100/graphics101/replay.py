# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Replay actual staged vertex/transfer expressions with RAM-backed adapter boundaries.
No Apple frameworks, Metal GPU execution, or pixel rasterization."""
from pathlib import Path
import json
import re
import subprocess
import sys
HERE = Path(__file__).resolve().parent

def section(text, start, end):
    if text.count(start) != 1: raise ValueError('ambiguous source: ' + start)
    return text.split(start,1)[1].split(end,1)[0]

def once(src, old, new):
    if src.count(old)!=1: raise ValueError('source changed: '+old)
    return src.replace(old,new)

def render(t, role):
    def read(p):return (t/'driver'/p).read_text()
    out=(HERE/(role+'-host.in')).read_text()
    if role=='vertex':
        pipeline=read('Pipeline.mm')
        inputs=section(pipeline,'struct VertexInput {','// Whatever Metal sets')
        inputs='struct VertexInput {'+inputs
        for key in ('descriptor.attributes','descriptor.layouts','attribute.bufferIndex','attribute.offset','layout.stepFunction','layout.stride','layout.stepRate'):
            inputs=inputs.replace(key,key.replace('.','->'))
        inputs=inputs.replace('descriptor->attributes[location].format','descriptor->attributes[location]->format')
        buffers='struct VertexBuffers {'+section(read('Pipeline.h'),'struct VertexBuffers {','\n};')+'\n};'
        draw='void Draws::bindVertexBuffers('+section(read('Draws.mm'),'void Draws::bindVertexBuffers(','\n}\n')+'\n}'
        modern='bool vertexInput(' in inputs
        icb = ''
        if modern:
            match = re.search(r'(if \([^\n]+_vertexBuffers\.shifted[^\n]+\)) \{\n[^\n]*\n\s*return false;\n\s*}',read('Draws.mm'))
            if not match: raise ValueError('missing indirect policy')
            icb = match.group(1) + ' return false;'
        out=out.replace('@ICB@',icb)
        out=out.replace('@BUFFERS@',buffers).replace('@INPUT@',inputs).replace('@DRAW@',draw).replace('@PLAN@',
            'return vertexInput(d,v,i,b);' if modern else 'i=vertexInput(d,v,b); return true;')
    else:
        heap=read('Heap.mm'); texture=read('Texture.mm'); transfers=read('Transfers.mm')
        gaps=section(heap,'NSUInteger to, BOOL *stop))visit {','\n}')
        placement=section(heap,'- (NSUInteger)place:(AdrenoResource *)resource size:(MTLSizeAndAlign)size at:(NSUInteger)offset {','\n}')
        placement=placement.replace('os_unfair_lock_lock(&_lock);','').replace('os_unfair_lock_unlock(&_lock);','')
        placement=once(placement,'__block NSUInteger','NSUInteger')
        placement=once(placement,'[self forEachGap:^','gaps([&]')
        placement=once(placement,'}];','});').replace('(__bridge const void *)','(const void *)').replace('= self;', '= this;')
        placement=once(placement,'logRefusal(@"a resource that the room in its heap is too small for");','')
        erase=section(heap,'- (void)vacate:(AdrenoResource *)resource {','\n}')
        erase=erase.replace('os_unfair_lock_lock(&_lock);','').replace('os_unfair_lock_unlock(&_lock);','').replace('(__bridge const void *)','(const void *)')
        backing_size=section(read('Device.mm'),'- (MTLSizeAndAlign)heapBufferSizeAndAlignWithLength:(NSUInteger)length options:(MTLResourceOptions)options {','\n}')
        alignment=section(read('Buffer.h'),'constexpr NSUInteger bufferAlignment = ',';')
        align='constexpr NSUInteger alignUp('+section(heap,'constexpr NSUInteger alignUp(','\n')
        out=out.replace('@GAPS@',gaps).replace('@PLACE@',placement).replace('@ERASE@',erase).replace('@SIZE@',backing_size).replace('@ALIGN@',align).replace('@ALIGNMENT@',alignment)
        heapbody=section(heap,'- (id<MTLTexture>)textureBufferWithDescriptor:(MTLTextureDescriptor *)descriptor at:(NSUInteger)offset {','\n}')
        heapbody=once(heapbody,'[self bufferWithLength:bytes options:descriptor.resourceOptions at:offset]','alloc(bytes,descriptor->resourceOptions,offset)')
        heapbody=once(heapbody,'[buffer newTextureWithDescriptor:descriptor offset:0 bytesPerRow:bytes]','view(buffer,descriptor,0,bytes)')
        heapbody=heapbody.replace('return nil;', 'return nullptr;').replace('= self;', '= this;')
        texel='struct Texels {'+section(transfers,'struct Texels {','// Describes a copy between PLACE')
        texel=texel.replace('texture.bufferOffset','texture->bufferOffset').replace('texture.buffer','texture->buffer')
        bytesfn='NSUInteger textureBufferBytes('+section(texture,'NSUInteger textureBufferBytes(', '\n')
        bytesfn=bytesfn.replace('descriptor.width','descriptor->width').replace('descriptor.pixelFormat','descriptor->pixelFormat')
        alias=section(texture,'- (void)makeAliasable {','\n}').replace('[super makeAliasable]','aliasable = true').replace('[_buffer makeAliasable]', 'release(_buffer)')
        out=out.replace('@ALLOC@',heapbody).replace('@ALIAS@',alias).replace('@TEXELS@',texel).replace('@BYTES@',bytesfn)
        for key,marker in [('WRITE','bool Transfers::copy(const Rows &source, const Place &destination, MTLSize size, MTLBlitOption options) {'),('READ','bool Transfers::copy(const Place &source, const Rows &destination, MTLSize size, MTLBlitOption options) {')]:
            out=out.replace('@'+key+'@',section(transfers,marker,'    VkBufferImageCopy region;')+'    return false;')
        for source, token in ((heap,'return [self textureBufferWithDescriptor:descriptor at:offset];'),
            (read('Device.mm'),'return [self heapBufferSizeAndAlignWithLength:textureBufferBytes(descriptor) options:descriptor.resourceOptions];')):
            if source.count(token)!=1:raise ValueError('missing texture-buffer admission')
    if re.search(r'@[A-Z]+@',out):raise ValueError('missing fixture substitution')
    return out

def exercise(t,out,cxx,roles=('vertex','heap')):
    results={}
    for role in roles:
        source=out/('graphics101-'+role+'.cpp'); binary=source.with_suffix('')
        source.write_text(render(t,role))
        subprocess.run([cxx,'-std=c++20','-O1','-g','-Wall','-Wextra','-Werror',*(['-no-pie'] if sys.platform=='linux' else []),
            '-fsanitize=address,undefined','-fno-sanitize-recover=all',source,'-o',binary],check=True)
        result=subprocess.run([binary.resolve()],check=True,stdout=subprocess.PIPE,text=True)
        results[role]=json.loads(result.stdout)
        print(role, result.stdout.strip(),flush=True)
    (out/'graphics101-host.json').write_text(json.dumps(results,indent=2)+'\n')
