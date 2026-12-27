// SPDX-License-Identifier: BSD-2-Clause-Patent
// No device or IOSurface. Exercise the driver's view and slot decisions
// with a recording heap at the Vulkan boundary.
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#include <algorithm>
#include <cassert>
#include <cstdio>
#include <memory>
#include <span>
#include <vector>

using VkImageView = uint32_t;
using VkImageUsageFlags = uint32_t;
enum : unsigned { VK_IMAGE_ASPECT_DEPTH_BIT = 2, VK_IMAGE_ASPECT_STENCIL_BIT = 4, VK_NULL_HANDLE = 0 };
enum : unsigned { VK_FORMAT_FEATURE_2_COLOR_ATTACHMENT_BIT = 1, VK_FORMAT_FEATURE_2_STORAGE_IMAGE_BIT = 2 };
enum : unsigned {
    VK_IMAGE_USAGE_TRANSFER_SRC_BIT = 1, VK_IMAGE_USAGE_TRANSFER_DST_BIT = 2, VK_IMAGE_USAGE_SAMPLED_BIT = 4,
    VK_IMAGE_USAGE_STORAGE_BIT = 8, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT = 16, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT = 32,
    VK_IMAGE_USAGE_TRANSIENT_ATTACHMENT_BIT = 64, VK_IMAGE_USAGE_INPUT_ATTACHMENT_BIT = 128
};
struct VkImageSubresourceRange { uint32_t aspectMask, baseMipLevel, levelCount, baseArrayLayer, layerCount; };
struct Heap { unsigned handle, slots, levels, sampled, writable, released; bool refuse; };
struct Device { Heap *_gpu; };
struct Shape {
    MTLPixelFormat pixelFormat = MTLPixelFormatRGBA8Unorm;
    MTLTextureType type = MTLTextureType2D;
    MTLTextureSwizzleChannels swizzle{};
    MTLTextureUsage usage = MTLTextureUsageUnknown;
    unsigned levels = 2;
    unsigned slices() const { return 1; }
};
static void logRefusal(NSString *) {}
static bool viewType(MTLTextureType, bool write) { return write; }
static Heap heap;
static void vkDestroyImageView(unsigned, VkImageView v, void *) { if (v) ++heap.released; }
namespace shader { struct TextureCodes {}; }
namespace format {
struct Coded { int format; };
static const Coded *coded(MTLPixelFormat) { return nullptr; }
static shader::TextureCodes decoding(Coded, int, bool) { return {}; }
}
namespace adreno {
static unsigned reserveTexture(Heap *h, unsigned count) {
    h->levels = count;
    return h->refuse ? 0 : ++h->slots;
}
static void writeTexture(Heap *h, unsigned slot, VkImageView sample, std::span<VkImageView> written) {
    assert(slot && sample == 17);
    h->sampled++;
    for (unsigned i = 0; i < written.size(); ++i) assert(written[i] == 32+i);
    h->writable += written.size();
}
}
#include "May.inc"

@interface Image : NSObject {
@public
    Shape _shape;
    Device *_device;
    uint32_t _aspects, _features, _firstLevel, _firstSlice, _slot;
    int _format;
    bool _shadersWrite, _codedRows;
    std::unique_ptr<shader::TextureCodes> _codes;
}
@property MTLStorageMode storageMode;
@end
@implementation Image
- (VkImageView)viewWithType:(bool)write range:(VkImageSubresourceRange)range
                    swizzle:(MTLTextureSwizzleChannels)swizzle usage:(VkImageUsageFlags)usage {
    assert(range.baseArrayLayer == 0 && range.layerCount == 1);
    assert(range.levelCount == (write ? 1 : _shape.levels));
    assert(usage == (write ? VK_IMAGE_USAGE_STORAGE_BIT : VK_IMAGE_USAGE_SAMPLED_BIT));
    return write ? 32 + range.baseMipLevel : 17;
}
#include "Image.inc"
@end

int main() {
    @autoreleasepool {
        Device d{&heap};
        for (auto usage : {MTLTextureUsageRenderTarget, MTLTextureUsagePixelFormatView, MTLTextureUsageUnknown,
                           MTLTextureUsageShaderRead, MTLTextureUsageShaderWrite}) {
            for (bool writable : {false, true}) for (bool refused : {false, true}) {
                heap = {};
                heap.refuse = refused;
                Image *p = [Image new];
                p->_device = &d;
                p->_features = VK_FORMAT_FEATURE_2_COLOR_ATTACHMENT_BIT | (writable ? VK_FORMAT_FEATURE_2_STORAGE_IMAGE_BIT : 0);
                p->_shape.usage = usage;
                p.storageMode = MTLStorageModePrivate;
                const bool write = writable && (usage == MTLTextureUsageUnknown || usage == MTLTextureUsageShaderWrite);
                const auto flags = [p imageUsage];
                assert(flags & VK_IMAGE_USAGE_SAMPLED_BIT);
                assert(bool(flags & VK_IMAGE_USAGE_STORAGE_BIT) == write);
                assert([p describe] == !refused);
                assert(heap.slots == !refused && heap.sampled == !refused);
                assert(heap.levels == (write ? 2u : 0u) && heap.writable == (!refused && write ? 2u : 0u));
                assert(heap.released == 1 + heap.levels && p->_shadersWrite == write);
                assert([p isFramebufferOnly] == (usage == MTLTextureUsageRenderTarget));
                assert(usage != MTLTextureUsageUnknown ? [p usage] == usage : ([p usage] & MTLTextureUsageShaderRead));
            }
        }
        heap = {};
        Image *transient = [Image new];
        transient->_device = &d;
        transient.storageMode = MTLStorageModeMemoryless;
        assert([transient describe] && !heap.sampled && !heap.slots && !heap.released);
        assert(([transient imageUsage] & VK_IMAGE_USAGE_SAMPLED_BIT) == 0);
        puts("PASS non-read usage descriptors, storage restrictions, memoryless, OOM cleanup and public getter");
    }
}
