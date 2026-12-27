// SPDX-License-Identifier: BSD-2-Clause-Patent
// Exercise the key callbacks and the pipeline consumer without opening a device.
#import <Metal/Metal.h>
#import <Foundation/Foundation.h>
#include <algorithm>
#include <cassert>
#include <optional>
#include "StageAbi.inc"

static_assert(sizeof(shader::CompileKey) == 152 && sizeof(shader::CompiledStage) == 768);
#define MTLFunctionVariant Y700TestVariant
@interface MTLFunctionVariant : NSObject
@end
@implementation MTLFunctionVariant
@end
@interface AdrenoFunctionVariant : MTLFunctionVariant {
@public
    shader::CompiledStage _compiled;
}
@end
@implementation AdrenoFunctionVariant
@end
#include "StageKeys.inc"
@interface Callbacks : NSObject
@end
@implementation Callbacks
#include "KeyCallbacks.inc"
@end

int main() {
    @autoreleasepool {
        auto descriptor = [MTLRenderPipelineDescriptor new];
        descriptor.rasterSampleCount = 4;
        auto callbacks = [Callbacks new];
        auto fragment = [AdrenoFunctionVariant new];
        auto &f = fragment->_compiled;
        f.key = compileKey(shader::Stage::Fragment, descriptor);
        assert(f.key.samples == 4);
        const auto plain = vertexKey(descriptor, nil);
        assert(plain == vertexKey(descriptor, fragment));
        assert(plain.stage == shader::Stage::Vertex && plain.samples == 0);
        f.varyings[30] = f.varyings[31] = shader::vertexNumbers;
        NSUInteger bytes = 0;
        void *v = [callbacks vertexFunctionKeyWithRenderPipelineDescriptor:descriptor options:0
                                                         nextStageVariant:fragment vertexKeySize:&bytes];
        assert(v && bytes == sizeof(shader::CompileKey));
        shader::CompiledStage vertex{};
        memcpy(&vertex.key, v, bytes);
        [callbacks freeVertexFunctionKey:v vertexKeySize:bytes];
        assert(vertex.key == vertexKey(descriptor, fragment) && vertex.key != plain);
        assert(vertex.key.varyings[30] == 1 && vertex.key.varyings[31] == 1);
        assert(f.key == compileKey(shader::Stage::Fragment, descriptor));
        vertex.codeBytes[0] = 4;
        auto out = [NSMutableData dataWithBytes:&vertex length:sizeof vertex];
        // An old header followed by payload may be at least as long as a new
        // header. Never accept a key match without the exact stage lengths.
        assert(stageProblem(out, vertex.key));
        [out increaseLengthBy:4];
        assert(!stageProblem(out, vertex.key));
        assert(stageProblem(out, plain));
        [out increaseLengthBy:1];
        assert(stageProblem(out, vertex.key));
        auto old = [NSMutableData dataWithLength:sizeof vertex + 32];
        memcpy(old.mutableBytes, &plain, 24);
        assert(stageProblem(old, plain));
        assert(stageProblem([NSMutableData dataWithLength:512], plain));
        vertex.key = plain;
        vertex.key.tessellation.vertices = 3;
        vertex.codeBytes[0] = 1;
        vertex.codeBytes[1] = 2;
        vertex.codeBytes[2] = 3;
        out = [NSMutableData dataWithBytes:&vertex length:sizeof vertex];
        [out increaseLengthBy:6];
        assert(!stageProblem(out, vertex.key));
        vertex.codeBytes[1] = 0;
        vertex.codeBytes[2] = 5;
        memcpy(out.mutableBytes, &vertex, sizeof vertex);
        assert(stageProblem(out, vertex.key));
        puts("PASS fragment to vertex keys, stage sizes, stale and mismatched outputs");
    }
}
