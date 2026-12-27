// SPDX-License-Identifier: BSD-2-Clause-Patent
// The RenderPass validation from the staged source, without a device.
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#include <cassert>
#include <cstdio>

enum Format { VK_FORMAT_D16_UNORM, VK_FORMAT_D32_SFLOAT, VK_FORMAT_S8_UINT, VK_FORMAT_D32_SFLOAT_S8_UINT };
struct Texture { Format _format; int _image; };
struct Attachment {
    Texture *texture, *resolveTexture;
    MTLStoreAction store;
    unsigned resolveMode;
};
struct RenderPass {
    Attachment _depth, _stencil;
    NSString *problemWithResolves() const;
    NSString *describe() const {
#include "DepthFormat.inc"
        return nil;
    }
};

#include "DepthResolve.inc"

int main() {
    Texture d{VK_FORMAT_D32_SFLOAT, 1}, s{VK_FORMAT_S8_UINT, 2}, ds{VK_FORMAT_D32_SFLOAT_S8_UINT, 3};
    Texture rd{VK_FORMAT_D32_SFLOAT, 4}, rs{VK_FORMAT_S8_UINT, 5};
    RenderPass p{{&d, &rd, MTLStoreActionMultisampleResolve, 1}, {&s, &rs, MTLStoreActionStoreAndMultisampleResolve, 1}};
    assert(!p.describe() && !p.problemWithResolves());
    p._depth.resolveMode = 0;
    assert(p.problemWithResolves());
    p._depth.store = MTLStoreActionStore;
    assert(!p.problemWithResolves());
    d._format = VK_FORMAT_D16_UNORM;
    assert(p.describe());
    p._stencil.texture = nullptr;
    assert(!p.describe());
    p._depth.texture = nullptr;
    p._stencil.texture = &s;
    assert(!p.describe() && !p.problemWithResolves());
    p._stencil.texture = p._depth.texture = &ds;
    assert(!p.describe());
    puts("PASS split D32/S8, combined DS, independent resolves, rejected depth filter and D16 + stencil");
}
