// SPDX-License-Identifier: BSD-2-Clause-Patent
// Framework replies and Vulkan recording are test doubles. Reuse the actual
// compute pipeline, encoder, key, variant caches, argument writer and hazards.
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#include "backend/adreno.h"
#include "driver/PipelineVariants.h"
#include "driver/Hazards.h"
#include <cassert>
#include <cstdio>
#include <memory>

static unsigned failures, checks;
static void expect(bool ok, const char *reason) {
    ++checks;
    if (!ok) {
        ++failures;
        fprintf(stderr, "FAIL %s\n", reason);
    }
}

static struct Trace {
    unsigned loads, creates, binds, pushes, launches, refreshes;
    VkPipeline bound;
    adreno::Dispatch work;
    uint64_t address;
} trace;

namespace adreno {
struct ShaderCode {};
ShaderCode *loadShader(Device *, std::span<const uint8_t> bytes) {
    assert(bytes.size() == 1);
    ++trace.loads;
    return new ShaderCode;
}
void freeShader(Device *, ShaderCode *code) { delete code; }
ShaderLink link(ShaderCode *s) { return {.shader = s}; }
uint32_t reserveSampler(Device *, const shader::SamplerState &) { abort(); }
void releaseSlot(Device *, uint32_t) { abort(); }
void dispatch(VkCommandBuffer, const Dispatch &work) {
    assert(trace.bound && trace.address);
    ++trace.launches;
    trace.work = work;
}
}

VkResult vkCreateComputePipelines(VkDevice, VkPipelineCache, uint32_t count, const VkComputePipelineCreateInfo *info,
                                  const VkAllocationCallbacks *, VkPipeline *pipeline) {
    assert(count == 1 && info->stage.stage == VK_SHADER_STAGE_COMPUTE_BIT);
    *pipeline = reinterpret_cast<VkPipeline>(uintptr_t(++trace.creates));
    return VK_SUCCESS;
}
void vkDestroyPipeline(VkDevice, VkPipeline, const VkAllocationCallbacks *) {}
void vkCmdBindPipeline(VkCommandBuffer, VkPipelineBindPoint kind, VkPipeline pipeline) {
    assert(kind == VK_PIPELINE_BIND_POINT_COMPUTE);
    trace.bound = pipeline;
    ++trace.binds;
}
void vkCmdPushConstants(VkCommandBuffer, VkPipelineLayout, VkShaderStageFlags, uint32_t offset, uint32_t size, const void *record) {
    assert(offset == shader::recordAddressOffset(shader::Stage::Compute) && size == sizeof trace.address);
    memcpy(&trace.address, record, size);
    ++trace.pushes;
}
void record(VkCommandBuffer, const Barrier &) {}
void logRefusal(NSString *) { abort(); }

@interface AdrenoMemory : NSObject {
@public
    std::atomic<uint64_t> _place;
    bool _tracked;
}
@end
@implementation AdrenoMemory
@end
using Hazards = HazardTracker<AdrenoMemory>;
using Accesses = AccessTable<AdrenoMemory>;

@interface AdrenoBuffer : NSObject {
@public
    uint64_t _address;
    VkBuffer _buffer;
    AdrenoMemory *_memory;
}
@end
@implementation AdrenoBuffer
@end
@interface AdrenoTexture : NSObject {
@public
    VkImage _image;
    uint32_t _slot;
    std::unique_ptr<shader::TextureCodes> _codes;
    struct { MTLPixelFormat pixelFormat; MTLTextureUsage usage; } _shape;
    bool _shadersWrite, _copied;
    AdrenoTexture *_second;
    AdrenoMemory *_memory;
}
@end
@implementation AdrenoTexture
- (void)refreshIn:(VkCommandBuffer)commands after:(Hazards &)hazards {
    ++trace.refreshes;
    trace.bound = VK_NULL_HANDLE;
    trace.address = 0;
}
- (void)writeBackIn:(VkCommandBuffer)commands after:(Hazards &)hazards { abort(); }
@end

#include "Arguments.inc"
struct Upkeep {
    std::vector<id> objects;
    std::vector<uint64_t> words;
    void retain(id object) { objects.push_back(object); }
    Slice allocate(size_t bytes) {
        words.assign((bytes + 7) / 8, 0);
        return {words.data(), uintptr_t(words.data()), VK_NULL_HANDLE, 0};
    }
};

@interface AdrenoFunctionVariant : NSObject {
@public
    shader::CompiledStage _compiled;
    NSData *_output;
}
@end
@implementation AdrenoFunctionVariant
@end

@interface Descriptor : NSObject <NSCopying>
@property MTLSize requiredThreadsPerThreadgroup;
@property NSUInteger maxTotalThreadsPerThreadgroup;
@property MTLLinkedFunctions *linkedFunctions;
@end
@implementation Descriptor
- (id)copyWithZone:(NSZone *)zone {
    Descriptor *copy = [Descriptor new];
    copy.requiredThreadsPerThreadgroup = self.requiredThreadsPerThreadgroup;
    copy.maxTotalThreadsPerThreadgroup = self.maxTotalThreadsPerThreadgroup;
    return copy;
}
@end

@class AdrenoDevice, AdrenoComputePipeline;
@interface PipelineBase : NSObject { AdrenoDevice *_ownerDevice; }
@end
@implementation PipelineBase
- (instancetype)initWithDevice:(AdrenoDevice *)device pipelineStateDescriptor:(MTLComputePipelineDescriptor *)descriptor {
    if ((self = [super init])) _ownerDevice = device;
    return self;
}
@end
@compatibility_alias _MTLComputePipelineState PipelineBase;
#include "PipelineTypes.inc"
#include "Stage.inc"
#include "Keys.inc"

unsigned residentThreads(const shader::CompileKey &);
enum class Reply { Good, Nested, NoMemory, Refused, MissingMask, WrongShape, CachedOtherShape, TooSmall, WrongKey };
@interface AdrenoDevice : NSObject {
@public
    adreno::Device *_gpu;
    adreno::Device _cpu;
    Reply _reply;
    std::vector<shader::CompileKey> _requests;
}
- (id)newComputePipelineStateWithDescriptor:(MTLComputePipelineDescriptor *)descriptor options:(MTLPipelineOption)options
                                reflection:(id)reflection error:(NSError **)error;
@end

@interface AdrenoCommandBuffer : NSObject {
@public
    AdrenoDevice *_device;
    Hazards _hazards;
    Upkeep _upkeep;
    unsigned _failures, _oom;
}
@end
@implementation AdrenoCommandBuffer
- (VkCommandBuffer)commands { return VK_NULL_HANDLE; }
- (void)fail:(NSString *)reason { assert(reason.length); ++_failures; }
- (void)failWithoutMemoryFor:(NSString *)what { assert(what.length); ++_oom; }
@end
#include "Pipeline.inc"

static constexpr uint64_t coded = uint64_t(1) << 63;
@implementation AdrenoDevice
- (id)newComputePipelineStateWithDescriptor:(MTLComputePipelineDescriptor *)descriptor options:(MTLPipelineOption)options
                                reflection:(id)reflection error:(NSError **)error {
    auto key = compileKey(descriptor);
    _requests.push_back(key);
    const unsigned limit = _reply == Reply::Nested ? residentThreads(key) :
                           key.threads[0] && _reply != Reply::TooSmall ? shader::mostThreads : 896;
    if (_reply == Reply::NoMemory || _reply == Reply::Refused || !limit) {
        if (error) *error = [NSError errorWithDomain:@"fixture" code:1
                            userInfo:@{NSLocalizedDescriptionKey: _reply == Reply::NoMemory ? noMemory : @"refused"}];
        return nil;
    }
    AdrenoFunctionVariant *kernel = [AdrenoFunctionVariant new];
    auto &compiled = kernel->_compiled;
    if (_reply == Reply::CachedOtherShape) {
        descriptor = [descriptor copy];
        auto size = descriptor.requiredThreadsPerThreadgroup;
        descriptor.requiredThreadsPerThreadgroup = MTLSizeMake(size.height, size.width, size.depth);
        key = compileKey(descriptor);
    }
    if (_reply == Reply::MissingMask) key.codedTextures = 0;
    compiled.key = key;
    if (_reply == Reply::WrongKey) ++compiled.key.threads[0];
    std::ranges::copy(key.threads, compiled.threads);
    if (_reply == Reply::WrongShape) std::swap(compiled.threads[0], compiled.threads[1]);
    compiled.maxTotalThreads = limit;
    compiled.threadgroupBytes = key.threads[0] ? 33 : 1;
    compiled.arguments.textures[0] = coded;
    compiled.arguments.codedTextures = key.codedTextures & compiled.arguments.textures[0];
    compiled.arguments.threadgroupBuffers = 1;
    compiled.arguments.readsGrid = 1;
    compiled.codeBytes[0] = 1;
    NSMutableData *out = [NSMutableData dataWithBytes:&compiled length:sizeof compiled];
    [out increaseLengthBy:1];
    kernel->_output = out;
    NSString *why = nil;
    id result = [[AdrenoComputePipeline alloc] initWithDevice:self descriptor:descriptor kernel:kernel error:&why];
    if (!result && error) *error = [NSError errorWithDomain:@"fixture" code:2 userInfo:@{NSLocalizedDescriptionKey:why}];
    return result;
}
@end

@interface EncoderBase : NSObject
@end
@implementation EncoderBase
- (instancetype)initWithCommandBuffer:(AdrenoCommandBuffer *)owner { return [super init]; }
@end
@interface AdrenoComputeEncoder : EncoderBase
- (void)refuse:(SEL)method;
@end
@interface AdrenoIndirectCommands : NSObject
@property AdrenoComputePipeline *alternate;
- (bool)executeRange:(NSRange)range inComputeEncoder:(AdrenoComputeEncoder *)encoder;
@end
#include "Encoder.inc"
@implementation AdrenoIndirectCommands
- (bool)executeRange:(NSRange)range inComputeEncoder:(AdrenoComputeEncoder *)encoder {
    [encoder setComputePipelineState:(id)self.alternate];
    [encoder dispatchThreadgroups:MTLSizeMake(1,1,1) threadsPerThreadgroup:MTLSizeMake(8,8,1)];
    return true;
}
@end

static constexpr MTLSize one{1,1,1}, small{32,28,1}, wideGroup{32,30,1}, other{16,15,4};

struct Run {
    AdrenoDevice *device = [AdrenoDevice new];
    AdrenoCommandBuffer *commands = [AdrenoCommandBuffer new];
    AdrenoComputeEncoder *encoder;
    AdrenoComputePipeline *base;
    AdrenoTexture *texture = [AdrenoTexture new];
    AdrenoBuffer *indirect = [AdrenoBuffer new];

    AdrenoComputePipeline *make(MTLSize required = {}, NSUInteger advertised = 0) {
        Descriptor *descriptor = [Descriptor new];
        descriptor.requiredThreadsPerThreadgroup = required;
        descriptor.maxTotalThreadsPerThreadgroup = advertised;
        return [device newComputePipelineStateWithDescriptor:(id)descriptor options:MTLPipelineOptionNone reflection:nil error:nullptr];
    }
    explicit Run(MTLSize required = {}, NSUInteger advertised = 0, Reply reply = Reply::Good) {
        trace = {};
        commands->_device = device;
        device->_gpu = &device->_cpu;
        device->_reply = reply;
        encoder = [[AdrenoComputeEncoder alloc] initWithCommandBuffer:commands dispatchType:MTLDispatchTypeSerial];
        base = make(required, advertised);
        assert(base);
        [encoder setComputePipelineState:(id)base];
        [encoder setThreadgroupMemoryLength:17 atIndex:0];
        texture->_memory = [AdrenoMemory new];
        texture->_slot = 9;
        texture->_codes = std::make_unique<shader::TextureCodes>();
        texture->_codes->plane = 37;
        indirect->_address = 0x100;
        indirect->_memory = [AdrenoMemory new];
    }
    void bindCodes() { [encoder setTexture:(id)texture atIndex:63]; }
    void dispatch(MTLSize size) { [encoder dispatchThreadgroups:one threadsPerThreadgroup:size]; }
    void indirectDispatch(MTLSize size) {
        [encoder dispatchThreadgroupsWithIndirectBuffer:(id)indirect indirectBufferOffset:4 threadsPerThreadgroup:size];
    }
    void grid(MTLSize size) { [encoder dispatchThreads:MTLSizeMake(33,31,1) threadsPerThreadgroup:size]; }
    uint32_t word(size_t offset) const {
        uint32_t value;
        assert(offset + sizeof value <= commands->_upkeep.words.size() * sizeof(uint64_t));
        memcpy(&value, reinterpret_cast<const char *>(commands->_upkeep.words.data()) + offset, sizeof value);
        return value;
    }
};

static void nestedBarrier() {
    for (unsigned route = 0; route < 3; ++route) {
        Run r({}, shader::mostThreads, Reply::Nested);
        r.bindCodes();
        r.dispatch(small);
        auto before = trace;
        expect(before.launches == 1 && before.binds == 1 && before.pushes == 1, "896 threads must fit");
        if (route == 0) r.dispatch(wideGroup);
        if (route == 1) r.grid(wideGroup);
        if (route == 2) r.indirectDispatch(wideGroup);
        const auto &keys = r.device->_requests;
        expect(keys.size() == 3 && keys.back().codedTextures == coded && keys.back().threads[0] == wideGroup.width &&
               keys.back().threads[1] == wideGroup.height && keys.back().threads[2] == wideGroup.depth,
               "960 threads bypassed exact compilation despite the IR3 limit");
        expect(r.commands->_failures == 1 && !r.commands->_oom && trace.launches == before.launches &&
               trace.bound == before.bound && trace.pushes == before.pushes && trace.binds == before.binds,
               "IR3 refusal must stop dispatch before binding, arguments and launch");
    }
}

static void binding() {
    Run r({}, shader::mostThreads);
    r.bindCodes();
    r.dispatch(small);
    auto &keys = r.device->_requests;
    expect(keys.size() == 2 && keys.back().codedTextures == coded, "requested high coded bit");
    expect(trace.binds == 1 && trace.pushes == 1 && trace.launches == 1 && trace.bound != r.base->_pipeline,
           "bind coded pipeline");
    VkPipeline narrow = trace.bound;
    shader::Arguments used = r.base->_kernel.arguments;
    used.codedTextures = coded;
    expect(r.word(used.codesOffset(63) + offsetof(shader::TextureCodes, plane)) == 37 &&
           r.word(used.threadgroupOffset(0)) == 16 && trace.work.threadgroupBytes == 48, "actual coded argument record");
    r.dispatch(wideGroup);
    VkPipeline exact = trace.bound;
    expect(keys.size() == 3 && keys.back().codedTextures == coded && keys.back().threads[0] == 32 &&
           keys.back().threads[1] == 30 && keys.back().threads[2] == 1, "coded request carried to exact compile");
    expect(exact != narrow && trace.binds == 2 && trace.pushes == 2 && trace.launches == 2 &&
           r.word(used.threadgroupOffset(0)) == 48 && trace.work.threadgroupBytes == 80, "rebind and rewrite with unchanged arguments");
    r.dispatch(wideGroup);
    expect(keys.size() == 3 && trace.binds == 2 && trace.pushes == 2 && trace.launches == 3, "identical dispatch reuses pipeline and record");
    r.dispatch(other);
    expect(keys.size() == 4 && trace.bound != exact && keys.back().threads[2] == 4 && trace.pushes == 3, "same volume, different shape");
    r.dispatch(small);
    expect(trace.bound == narrow && trace.binds == 4 && trace.pushes == 4 && keys.size() == 4, "back to coded base");
    r.grid(wideGroup);
    expect(trace.bound == exact && trace.work.threadsPerGrid[0] == 33 && r.word(used.gridOffset()) == 33 &&
           trace.binds == 5 && trace.pushes == 5 && keys.size() == 4, "unaligned dispatch and exact cache hit");
    r.indirectDispatch(wideGroup);
    expect(trace.bound == exact && trace.work.indirect == 0x104 && trace.binds == 5 && trace.pushes == 6 &&
           r.word(used.gridOffset()) == 0 && r.commands->_hazards.accessed(r.indirect->_memory), "indirect dispatch and argument grid reset");
    [r.encoder setTexture:nil atIndex:63];
    r.dispatch(wideGroup);
    expect(keys.size() == 5 && !keys.back().codedTextures && trace.bound != exact, "uncoded scope has its own wide cache");
    r.texture->_copied = true;
    r.bindCodes();
    r.dispatch(wideGroup);
    expect(keys.size() == 5 && trace.bound == exact && trace.refreshes == 1, "mask restored and copied texture refreshed");
    auto binds = trace.binds;
    r.dispatch(wideGroup);
    expect(trace.refreshes == 1 && trace.binds == binds, "a copy is refreshed once");
    AdrenoTexture *another = [AdrenoTexture new];
    another->_memory = [AdrenoMemory new];
    another->_codes = std::make_unique<shader::TextureCodes>();
    another->_image = reinterpret_cast<VkImage>(uintptr_t(1));
    another->_copied = true;
    [r.encoder setTexture:(id)another atIndex:63];
    r.dispatch(wideGroup);
    ++binds;
    expect(trace.refreshes == 2 && trace.binds == binds && trace.bound == exact && keys.size() == 5,
           "refresh invalidates a previously bound exact pipeline despite unchanged mask");
    AdrenoIndirectCommands *commands = [AdrenoIndirectCommands new];
    commands.alternate = r.make();
    [r.encoder executeCommandsInBuffer:(id)commands withRange:NSMakeRange(0,1)];
    auto after = keys.size();
    r.dispatch(wideGroup);
    expect(trace.bound == exact && keys.size() == after && trace.binds == binds + 2, "restore original state after indirect commands");
    expect(!r.commands->_failures && !r.commands->_oom, "no errors on valid dispatches");
}

static void rejected() {
    for (auto reply : {Reply::Refused, Reply::WrongKey, Reply::TooSmall, Reply::MissingMask, Reply::WrongShape, Reply::CachedOtherShape}) {
        Run r;
        r.bindCodes();
        r.dispatch(small);
        auto prior = trace;
        r.device->_reply = reply;
        r.dispatch(wideGroup);
        r.device->_reply = Reply::Good;
        r.dispatch(wideGroup);
        expect(r.commands->_failures == 2 && !r.commands->_oom && r.device->_requests.size() == 3 &&
               trace.bound == prior.bound && trace.binds == prior.binds && trace.launches == prior.launches && trace.pushes == prior.pushes,
               reply == Reply::MissingMask ? "wrong wide coded mask was bound or cached as success" :
               reply == Reply::CachedOtherShape ? "a cached pipeline of another shape was accepted" :
               reply == Reply::WrongShape ? "wrong exact shape was bound or cached as success" : "definitive wide refusal");
    }
    Run r;
    r.bindCodes();
    r.device->_reply = Reply::MissingMask;
    r.dispatch(small);
    expect(r.commands->_failures == 1 && !trace.launches, "coded base mask mismatch");
}

static void retry() {
    Run r;
    r.bindCodes();
    r.dispatch(small);
    r.device->_reply = Reply::NoMemory;
    r.dispatch(wideGroup);
    expect(r.commands->_oom == 1 && !r.commands->_failures && trace.launches == 1 && trace.binds == 1,
           "transient memory failure does not bind");
    r.device->_reply = Reply::Good;
    AdrenoCommandBuffer *fresh = [AdrenoCommandBuffer new];
    fresh->_device = r.device;
    AdrenoComputeEncoder *next = [[AdrenoComputeEncoder alloc] initWithCommandBuffer:fresh dispatchType:MTLDispatchTypeSerial];
    [next setComputePipelineState:(id)r.base];
    [next setTexture:(id)r.texture atIndex:63];
    [next dispatchThreadgroups:one threadsPerThreadgroup:wideGroup];
    expect(!fresh->_failures && !fresh->_oom && trace.launches == 2 && trace.binds == 2 && r.device->_requests.size() == 4,
           "fresh command buffer retries exact compile after memory returns");
}

static void sizes() {
    Run r;
    constexpr NSUInteger alias = (NSUInteger(1) << 32) + 1;
    constexpr NSUInteger wrap = (NSUInteger(1) << 63) + 1;
    for (MTLSize bad : {MTLSize{0,1,1}, {1,0,1}, {1,1,0}, {1025,1,1}, {33,32,1}, {1024,1024,1024},
                        {alias,1,1}, {1,alias,1}, {1,1,alias}, {wrap,2,1}, {2,1,wrap}, {NSUIntegerMax,NSUIntegerMax,1}}) {
        unsigned count = r.commands->_failures;
        r.dispatch(bad);
        r.grid(bad);
        r.indirectDispatch(bad);
        expect(r.commands->_failures == count + 3 && !trace.launches && !trace.binds && !trace.pushes && r.device->_requests.size() == 1,
               "all dispatch entries reject before divide, narrowing and cache lookup");
    }
    for (MTLSize bad : {MTLSize{wrap,2,1}, {1,wrap,2}, {NSUIntegerMax,NSUIntegerMax,1}, {wrap,960,1}}) {
        unsigned count = r.commands->_failures;
        expect(![r.base pipelineForThreadgroup:bad in:r.commands] && r.commands->_failures == count + 1 &&
               r.device->_requests.size() == 1, "selector accepted a wrapped product before exact-key packing");
    }
    Run fixed(wideGroup);
    fixed.dispatch(wideGroup);
    fixed.dispatch(other);
    fixed.dispatch(small);
    expect(trace.launches == 1 && fixed.commands->_failures == 2 && fixed.device->_requests.size() == 1,
           "fixed-size pipeline accepts only its required dimensions");
    fixed.device->_reply = Reply::WrongShape;
    expect(!fixed.make(wideGroup), "a mismatched compiler shape became a fixed pipeline");
    fixed.device->_reply = Reply::Good;
    for (MTLSize bad : {MTLSize{65537,1,1}, {1,65537,1}, {1,1,65537}, {wrap,2,1}, {1,0,1}, {33,32,1}}) {
        unsigned loaded = trace.loads;
        expect(!fixed.make(bad) && trace.loads == loaded, "invalid required dimensions reached shader loading");
    }
}

int main() {
    @autoreleasepool {
        nestedBarrier();
        binding();
        rejected();
        retry();
        sizes();
        printf("dispatch checks=%u, failures=%u\n", checks, failures);
    }
    return failures != 0;
}
