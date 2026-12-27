// SPDX-License-Identifier: BSD-2-Clause-Patent
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#import <IOSurface/IOSurface.h>
#include <cassert>
#include <cstdio>

namespace format {
struct Info { NSUInteger blockWidth, blockBytes; };
static const Info &info(MTLPixelFormat f) {
    static Info valid{1, 4}, compressed{4, 8}, invalid{};
    if (f == MTLPixelFormatRGBA8Unorm) return valid;
    if (f == MTLPixelFormatBC1_RGBA) return compressed;
    return invalid;
}
}

struct Gpu { struct { NSUInteger linearTextureAlignment; } limits; };
@interface Descriptor : NSObject
@property MTLPixelFormat pixelFormat;
@property MTLTextureType textureType;
@property NSUInteger width, height, mipmapLevelCount;
@end
@implementation Descriptor
@end
@interface Properties : NSObject {
@public
    Gpu *_gpu;
}
@end
@implementation Properties
#include "Shared.inc"
@end

int main() {
    @autoreleasepool {
        Gpu gpu{{256}};
        Properties *p = [Properties new];
        p->_gpu = &gpu;
        Descriptor *d = [Descriptor new];
        d.width = 513;
        d.height = 3;
        d.mipmapLevelCount = 1;
        d.pixelFormat = MTLPixelFormatRGBA8Unorm;
        d.textureType = MTLTextureType2D;
        auto get = [&] { return [p copyIOSurfaceSharedTextureProperties:(MTLTextureDescriptor *)d]; };
        id first = get(), second = get();
        assert([first isKindOfClass:NSMutableDictionary.class]);
        assert([first[(__bridge NSString *)kIOSurfaceBytesPerRow] unsignedIntegerValue] == 2304);
        assert([first[(__bridge NSString *)kIOSurfaceAllocSize] unsignedIntegerValue] == 6912);
        first[@"textureAttributes"] = @17;
        assert([first[@"textureAttributes"] intValue] == 17 && !second[@"textureAttributes"]);
        d.mipmapLevelCount = 2;
        assert(!get());
        d.mipmapLevelCount = 1;
        d.textureType = MTLTextureType3D;
        assert(!get());
        d.textureType = MTLTextureType2D;
        d.pixelFormat = MTLPixelFormatBC1_RGBA;
        assert(!get());
        d.pixelFormat = MTLPixelFormatInvalid;
        assert(!get());
        puts("PASS mutable independent shared-texture metadata, aligned sizes and rejected formats");
    }
}
