// SPDX-License-Identifier: LicenseRef-MITNC-1.0
// Isolated build never selects a system device. Build the system validator separately.
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#import <IOKit/IOKitLib.h>
#import <IOSurface/IOSurface.h>
#import <objc/runtime.h>
#import <CommonCrypto/CommonDigest.h>
#include <dlfcn.h>
#include <signal.h>
#include <unistd.h>
#include <mach-o/loader.h>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <cmath>
#include <ctime>
#include <initializer_list>
#include "NativeMetalV2FFI.h"
#include "nm_ycbcr_2p_metallib.h"

@protocol ProbeDriver
- (instancetype)initWithAcceleratorPort:(io_service_t)port;
- (io_service_t)acceleratorPort;
- (NSDictionary<NSString *,NSNumber *> *)nmTelemetrySnapshot;
@end

namespace {
#ifdef OP1_SYSTEM
static id<MTLDevice> defaultDevice;
#endif
constexpr uint32_t chip = 0x44050001u;
constexpr char suiteSHA[] = "b82e93f7b1fba8a8d76f59335d4d4f5afb7cda8303718ec244ba3bd26e7005c6";
constexpr unsigned width=128, height=64, stride=width*4;
static const char *step="参数";
static void timeout(int) {
    constexpr char text[]="超时：当前步骤超过截止时间，探针退出；请先检查系统响应，不要连续重试。\n";
    (void)write(STDERR_FILENO,text,sizeof(text)-1);
    _exit(124);
}
static void begin(const char *label) {
    step=label;
    alarm(25);
    printf("检查 %s\n",label);
}
[[noreturn]] static void fail(const char *why,int rc=1) {
    fprintf(stderr,"失败 [%s] %s\n",step,why);
    _exit(rc);
}
static void check(bool ok,const char *why) { if(!ok) fail(why); }
static void metalError(NSError *err) {
    if(err) {
        fprintf(stderr,"Metal 错误码 %ld\n",long(err.code));
        fail("插件返回错误，未通过本项");
    }
}
static bool mode(const char *arg,const char *name) {return strcmp(arg,name)==0;}
static NSString *canonical(NSString *path) {
    return path.stringByStandardizingPath.stringByResolvingSymlinksInPath;
}
static NSString *absolute(const char *v) {
    NSString *s=[NSString stringWithUTF8String:v];
    check(s && s.isAbsolutePath,"必须指定绝对路径");
    return canonical(s);
}
static NSData *readFile(NSString *p,NSUInteger limit) {
    NSDictionary *attrs=[[NSFileManager defaultManager] attributesOfItemAtPath:p error:nil];
    check([attrs.fileType isEqualToString:NSFileTypeRegular] && attrs.fileSize>0 &&
          attrs.fileSize<=limit,"文件缺失、非普通文件或长度错误");
    NSData *d=[NSData dataWithContentsOfFile:p];
    check(d && d.length==attrs.fileSize,"文件读取失败或内容已变化");
    return d;
}
static NSString *sha(NSData *d) {
    uint8_t digest[CC_SHA256_DIGEST_LENGTH];
    CC_SHA256(d.bytes,CC_LONG(d.length),digest);
    char hex[2*sizeof(digest)+1];
    for(unsigned i=0;i<sizeof(digest);++i)snprintf(hex+2*i,3,"%02x",digest[i]);
    return [NSString stringWithUTF8String:hex];
}
static bool markerOK(NSData *marker,NSString *hash) {
    NSString *s=[[NSString alloc] initWithData:marker encoding:NSASCIIStringEncoding];
    return hash.length==64 && ([s isEqualToString:hash] || [s isEqualToString:[hash stringByAppendingString:@"\n"]]);
}
static bool sameFile(const char *p,NSString *expected) {
    return p && [canonical([NSString stringWithUTF8String:p]) isEqualToString:expected];
}
static void verifyImage(Class cls,SEL method,NSString *exe) {
    Method m=class_getInstanceMethod(cls,method);
    Dl_info info{};
    check(m && dladdr(reinterpret_cast<const void *>(method_getImplementation(m)),&info) &&
          sameFile(info.dli_fname,exe),"设备方法不属于指定插件");
}
struct Driver {
    Class cls;
    NSString *exe;
    decltype(&nm_v2_device_create) create;
    decltype(&nm_v2_device_get_info) info;
    decltype(&nm_v2_device_destroy) destroy;
};
static Driver plugin(NSString *dir) {
    begin("插件发布标记与 arm64e 镜像");
#ifdef OP1_SYSTEM
    check([dir isEqualToString:@"/System/Library/Extensions/NativeAdrenoMetal.bundle"],
          "只允许系统图形插件路径");
#else
    check([dir.lastPathComponent isEqualToString:@"NativeAdrenoMetal.bundle"] &&
          ![dir hasPrefix:@"/System/"] && ![dir hasPrefix:@"/Library/GPUBundles/"],
          "仅接受独立目录内的 NativeAdrenoMetal.bundle");
#endif
    check(!getenv("NATIVE_ADRENO_METAL_FORCE_PUBLISH") && !getenv("DYLD_INSERT_LIBRARIES") &&
          !getenv("DYLD_LIBRARY_PATH") && !getenv("DYLD_FRAMEWORK_PATH"),"拒绝强制发布或动态库注入环境");
    check(!objc_lookUpClass("NativeAdrenoMetalDevice") && !objc_lookUpClass("NMV2MetalDevice"),
          "已经载入其他 Native Metal 设备");
    NSString *exe=[dir stringByAppendingPathComponent:@"Contents/MacOS/NativeAdrenoMetal"];
    NSString *mp=[dir.stringByDeletingLastPathComponent stringByAppendingPathComponent:@"NativeAdrenoMetal.publish"];
    check([canonical(exe) isEqual:exe] && [canonical(mp) isEqual:mp],"插件或发布标记不能重定向");
    NSData *marker=readFile(mp,65),*binary=readFile(exe,256u<<20);
    NSString *hash=sha(binary);
    check(markerOK(marker,hash),"发布标记与插件 SHA-256 不符");
    mach_header_64 header{};
    check(binary.length>=sizeof(header),"插件文件过短");
    memcpy(&header,binary.bytes,sizeof(header));
    check(header.magic==MH_MAGIC_64 && header.filetype==MH_BUNDLE &&
          header.cputype==CPU_TYPE_ARM64 && (header.cpusubtype & ~CPU_SUBTYPE_MASK)==CPU_SUBTYPE_ARM64E,
          "仅接受单架构 arm64e Mach-O bundle");
    NSBundle *bundle=[NSBundle bundleWithPath:dir];
    check([bundle.bundleIdentifier isEqual:@"org.erhai.NativeAdrenoMetal"] &&
          [[bundle objectForInfoDictionaryKey:@"NSPrincipalClass"] isEqual:@"NativeAdrenoMetalDevice"] &&
          [bundle.executablePath isEqual:exe],"插件元数据或可执行路径不匹配");
    NSData *metadata=readFile([dir stringByAppendingPathComponent:@"Contents/Resources/gpu-build.json"],8192);
    NSDictionary *build=[NSJSONSerialization JSONObjectWithData:metadata options:0 error:nil];
    check([build isKindOfClass:NSDictionary.class] && [build[@"revision"] isEqual:@"OP1"] &&
          [build[@"commit"] isEqual:@"1051572d4bfa74392c88fd4aa8f4db662156150e"] &&
          [build[@"board"] isEqual:@"Y700 TB322FC"] && [build[@"io"] isEqual:@"direct-v2"],
          "不是 Y700 OP1 直连插件");
    printf("通过 插件 SHA-256 %s\n",hash.UTF8String);
#ifdef OP1_SYSTEM
    begin("通过 Metal 框架选择系统默认设备");
    io_service_t gpu = IOServiceGetMatchingService(kIOMainPortDefault,IOServiceMatching("NativeAdrenoGpuPublished"));
    check(gpu,"未发现 Y700 GPU 服务");
    IOObjectRelease(gpu);
    defaultDevice = MTLCreateSystemDefaultDevice();
    check(defaultDevice != nil,"系统未能发布默认 Metal 设备");
    void *lib=dlopen(exe.fileSystemRepresentation,RTLD_FIRST|RTLD_NOLOAD|RTLD_NOW);
    check(lib,"系统未载入目标插件");
#else
    begin("仅在探针进程内加载指定插件");
    setenv("NATIVE_METAL_DISABLE_DISK_CACHE","1",1);
    void *lib=dlopen(exe.fileSystemRepresentation,RTLD_FIRST|RTLD_LOCAL|RTLD_NOW);
    check(lib,"dlopen 失败，请检查签名、系统加载策略及依赖");
#endif
    Class cls=objc_lookUpClass("NativeAdrenoMetalDevice");
    check(cls && sameFile(class_getImageName(cls),exe) && bundle.principalClass==cls,
          "主类来源与指定镜像不符");
    verifyImage(cls,@selector(initWithAcceleratorPort:),exe);
    auto supports=reinterpret_cast<uint32_t (*)(uint32_t)>(dlsym(lib,"nm_pm4_a740_supports_chip"));
    check(supports && supports(chip) && !supports(0xdeadbeef),"PM4 不支持 A830");
    check(!dlsym(lib,"nm_v2_host_test_touch_air_compiler") &&
          !dlsym(lib,"nm_v2_create_host_test_device") &&
          dlsym(lib,"nm_pm4_a740_emit_batch_inprocess_borrowed") && dlsym(lib,"nm_air_compile"),
          "模拟设备或缺少 A830 编译/提交接口");
    Driver drv{cls,exe,reinterpret_cast<decltype(Driver::create)>(dlsym(lib,"nm_v2_device_create")),
               reinterpret_cast<decltype(&nm_v2_device_get_info)>(dlsym(lib,"nm_v2_device_get_info")),
               reinterpret_cast<decltype(&nm_v2_device_destroy)>(dlsym(lib,"nm_v2_device_destroy"))};
    check(drv.create,"缺少 V2 创建入口");
    check(drv.info && drv.destroy,"缺少 V2 设备接口");
    puts("通过 OP1 插件入口与类来源，确认 A830 命令编码器可用");
    return drv;
}
static id<MTLDevice> physical(Driver drv) {
    begin("Y700 物理 GPU 服务与 V2 芯片查询");
    io_iterator_t services=IO_OBJECT_NULL;
    check(IOServiceGetMatchingServices(kIOMainPortDefault,IOServiceMatching("NativeAdrenoGpuPublished"),
                                     &services)==KERN_SUCCESS && services,"无法查询 Adreno 服务");
    io_service_t provider=IOIteratorNext(services);
    check(provider && !IOIteratorNext(services),"未找到唯一 NativeAdrenoGpuPublished，拒绝系统设备回退");
    IOObjectRelease(services);
    io_iterator_t it=0;
    check(IORegistryEntryGetChildIterator(provider,kIOServicePlane,&it)==KERN_SUCCESS,"读取 GPU 子服务失败");
    io_service_t port=0;
    while(io_service_t child=IOIteratorNext(it)) {
        if(IOObjectConformsTo(child,"AGXAccelerator")) {
            check(!port,"发现多个候选加速器");
            port=child;
        } else IOObjectRelease(child);
    }
    IOObjectRelease(it);
    IOObjectRelease(provider);
    uint64_t rid=0;
    check(port && IORegistryEntryGetRegistryEntryID(port,&rid)==KERN_SUCCESS && rid,
          "缺少可验证的 AGXAccelerator 子服务");
    NmV2Device *raw=nullptr;
    NmV2DeviceInfo info{};
    int rc=drv.create(port,&raw);
    if(!rc && raw)rc=drv.info(raw,&info);
    if(raw)drv.destroy(raw);
    if(rc) {
        fprintf(stderr,"V2 设备接口错误码 %d\n",rc);
        fail("打开加速器或芯片查询失败，请核对内核与插件的用户客户端 ABI");
    }
    check(info.chip_id==chip && info.gmem_bytes && info.va_size && info.max_bo_bytes,
          "设备信息缺失或并非 0x44050001");
    begin("实例化并核对 Metal 设备、加速器和注册表身份");
#ifdef OP1_SYSTEM
    id obj=defaultDevice;
#else
    id obj=[(id<ProbeDriver>)[drv.cls alloc] initWithAcceleratorPort:port];
#endif
    id<MTLDevice> dev=obj;
    check(dev && object_getClass(obj)==objc_lookUpClass("NMV2MetalDevice"),"错误的运行时设备类型");
    for(SEL sel:{@selector(registryID),@selector(acceleratorPort),@selector(newCommandQueue),
                 @selector(name),@selector(nmTelemetrySnapshot)})
        verifyImage(object_getClass(obj),sel,drv.exe);
    check(dev.registryID==rid && [(id<ProbeDriver>)obj acceleratorPort]==port &&
          [dev.name containsString:@"Adreno 830"],"设备身份不匹配，停止测试");
    IOObjectRelease(port);
    puts("通过 指定插件绑定物理 Adreno 830，芯片 0x44050001");
    return dev;
}

static id<MTLCommandBuffer> next(id<MTLCommandQueue> q) {
    auto cb=[q commandBuffer];
    check(cb && cb.device==q.device && cb.commandQueue==q,"命令缓冲区来源有误");
    return cb;
}
struct Counts { unsigned long long submitted,completed; };
static Counts counters(id<MTLDevice> device) {
    auto stats=[(id<ProbeDriver>)device nmTelemetrySnapshot];
    auto s=stats[@"submit_count"],c=stats[@"completed_count"];
    check([s isKindOfClass:[NSNumber class]] && [c isKindOfClass:[NSNumber class]],
          "缺少本设备提交计数，无法确认物理执行");
    return {s.unsignedLongLongValue,c.unsignedLongLongValue};
}
static void submit(id<MTLCommandBuffer> cb) {
    Counts before=counters(cb.device);
    printf("提交 %s\n",step);
    uint64_t start=clock_gettime_nsec_np(CLOCK_MONOTONIC_RAW);
    [cb commit];
    while(true) {
        auto status=cb.status;
        if(clock_gettime_nsec_np(CLOCK_MONOTONIC_RAW)-start>10000000000ull)
            fail("命令在 10 秒内未完成",124);
        if(status>=MTLCommandBufferStatusCompleted)break;
        usleep(2000);
    }
    metalError(cb.error);
    check(cb.status==MTLCommandBufferStatusCompleted,"命令未正常完成");
    Counts after=counters(cb.device);
    // Empty/elided submissions can complete in Metal without emitting a
    // backend batch. Completion samples count drain operations, not frames.
    printf("命令已完成，设备提交 %llu → %llu，完成计数 %llu → %llu\n",
           before.submitted,after.submitted,before.completed,after.completed);
    check(after.submitted>before.submitted,"没有新的后端提交，拒绝空操作或 CPU 替代结果");
}
static id<MTLBuffer> shared(id<MTLDevice> d,size_t bytes) {
    auto b=[d newBufferWithLength:bytes options:MTLResourceStorageModeShared];
    check(b && b.device==d && b.length>=bytes && b.contents,"共享缓冲区不可用");
    return b;
}
#include "color.inc"
#include "blocks.inc"
static void blit(id<MTLCommandQueue> q) {
    begin("上传 → 私有缓冲区 → 共享缓冲区读回");
    constexpr size_t N=16384,pad=256,total=N+2*pad;
    auto src=shared(q.device,total),dst=shared(q.device,total);
    auto mid=[q.device newBufferWithLength:N options:MTLResourceStorageModePrivate];
    check(mid && mid.device==q.device && mid.storageMode==MTLStorageModePrivate &&
          mid!=src && mid!=dst && src!=dst,"私有中转缓冲区不可用");
    auto *source=static_cast<uint8_t *>(src.contents);
    auto *out=static_cast<uint8_t *>(dst.contents);
    memset(out,0xcc,total);
    for(size_t i=0;i<total;++i)source[i]=uint8_t(71*i+(i>>8)+17);
    for(int i=0;i<2;++i){
        auto cb=next(q);
        auto enc=[cb blitCommandEncoder];
        check(enc!=nil,"无法创建复制编码器");
        [enc copyFromBuffer:i?mid:src sourceOffset:i?0:pad toBuffer:i?dst:mid destinationOffset:i?pad:0 size:N];
        [enc endEncoding];
        submit(cb);
    }
    for(size_t i=0;i<total;++i) {
        uint8_t expected=uint8_t(71*i+(i>>8)+17);
        check(source[i]==expected && out[i]==(i>=pad && i<pad+N ? expected : 0xcc),
              "上传、读回或两端保护字节不一致");
    }
    puts("通过 16 KiB 复制与两端保护区");
}
static id<MTLLibrary> suite(id<MTLDevice> d,NSString *path) {
    begin("校验并装入预编译 A830 AIR");
    NSData *bytes=readFile(path,1<<20);
    check([sha(bytes) isEqualToString:@(suiteSHA)],"a830_suite.metallib 摘要不符");
    dispatch_data_t data=dispatch_data_create(bytes.bytes,bytes.length,nullptr,DISPATCH_DATA_DESTRUCTOR_DEFAULT);
    NSError *error=nil;
    auto lib=[d newLibraryWithData:data error:&error];
    metalError(error);
    check(lib && lib.device==d,"预编译 AIR 装入失败");
    return lib;
}
using Half=__fp16;
struct Params { Half scale,bias; uint32_t count; };
static_assert(sizeof(Params)==8 && offsetof(Params,count)==4);
static constexpr unsigned threads=128;
static float value(unsigned i) { return float(int(i*13%61)-30)/8; }
static float expected(unsigned i) { return (value(i)*0.5f+0.25f)*1.25f-0.125f; }
static bool validCompute(const Half *dst) {
    for(unsigned i=0;i<threads*4;++i)if(float(dst[i])!=expected(i))return false;
    for(unsigned i=threads*4;i<(threads+64)*4;++i)if(float(dst[i])!=-99)return false;
    return true;
}
static void compute(id<MTLCommandQueue> q,id<MTLLibrary> lib) {
    begin("AIR 计算 a830_compute_fp16_fma，128 个 half4 和越界保护");
    auto d=q.device;
    auto fn=[lib newFunctionWithName:@"a830_compute_fp16_fma"];
    check(fn && fn.functionType==MTLFunctionTypeKernel && fn.device==d,"计算函数未就绪");
    NSError *err=nil;
    auto state=[d newComputePipelineStateWithFunction:fn error:&err];
    metalError(err);
    check(state && state.device==d && state.maxTotalThreadsPerThreadgroup>=64,"计算管线不可用");
    constexpr size_t count=(threads+64)*4;
    auto src=shared(d,count*sizeof(Half)),dst=shared(d,count*sizeof(Half)),params=shared(d,sizeof(Params));
    auto *a=static_cast<Half *>(src.contents),*b=static_cast<Half *>(dst.contents);
    for(unsigned i=0;i<count;++i){a[i]=value(i);b[i]=-99;}
    Params p{0.5f,0.25f,threads};
    memcpy(params.contents,&p,sizeof(p));
    auto cb=next(q);
    auto enc=[cb computeCommandEncoder];
    check(enc!=nil,"计算编码器不可用");
    [enc setComputePipelineState:state];
    [enc setBuffer:src offset:0 atIndex:0];
    [enc setBuffer:dst offset:0 atIndex:1];
    [enc setBuffer:params offset:0 atIndex:2];
    [enc dispatchThreadgroups:MTLSizeMake(3,1,1) threadsPerThreadgroup:MTLSizeMake(64,1,1)];
    [enc endEncoding];
    submit(cb);
    check(validCompute(b),"FP16 运算结果或第 3 个线程组的保护区不一致");
    puts("通过 512 个精确 FP16 结果和 256 个保护值");
}
static MTLTextureDescriptor *target() {
    auto desc=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm
                          width:width height:height mipmapped:NO];
    desc.storageMode=MTLStorageModeShared;
    desc.usage=MTLTextureUsageRenderTarget;
    return desc;
}
static id<MTLRenderCommandEncoder> pass(id<MTLCommandBuffer> cb,id<MTLTexture> tex) {
    check(tex && tex.device==cb.device && tex.width==width && tex.height==height,"离屏目标不可用");
    auto rp=[MTLRenderPassDescriptor renderPassDescriptor];
    auto color=rp.colorAttachments[0];
    color.texture=tex;
    color.loadAction=MTLLoadActionClear;
    color.storeAction=MTLStoreActionStore;
    color.clearColor=MTLClearColorMake(0,1,0,1);
    auto encoder=[cb renderCommandEncoderWithDescriptor:rp];
    check(encoder!=nil,"渲染编码器不可用");
    return encoder;
}
// Indices 0/8/16 force material_id = 0 for all vertices. LUT index zero
// yields (0.11,0.22,0.33,1) * (0.25,0.25,0.25,0) + (0.81,0.92,0.13,1).
static bool pixels(const uint8_t *data,size_t pitch,bool draw) {
    if(!data || pitch<stride)return false;
    constexpr int green[4]={0,255,0,255},lit[4]={54,249,214,255};
    for(unsigned y=0;y<height;y++)for(unsigned x=0;x<width;x++) {
        const bool inside=draw && x>=16 && x<width-16 && y>=8 && y<height-8;
        const int *want=inside?lit:green;
        for(unsigned c=0;c<4;c++)
            if(abs(int(data[y*pitch+4*x+c])-want[c])>(inside?1:0))return false;
    }
    return true;
}
static void readTexture(id<MTLTexture> tex,bool draw) {
    uint8_t image[height*stride]{};
    [tex getBytes:image bytesPerRow:stride fromRegion:MTLRegionMake2D(0,0,width,height) mipmapLevel:0];
    check(pixels(image,stride,draw),"离屏 BGRA 像素不匹配");
}
static void render(id<MTLCommandQueue> q,id<MTLLibrary> lib) {
    begin("离屏渲染，BGRA 清屏与逐像素读回");
    auto d=q.device;
    auto tex=[d newTextureWithDescriptor:target()];
    auto cb=next(q);
    auto encoder=pass(cb,tex);
    [encoder endEncoding];
    submit(cb);
    readTexture(tex,false);
    puts("通过 8192 个清屏像素");

    begin("AIR 顶点与片元着色、索引绘制、裁剪及读回");
    auto desc=[MTLRenderPipelineDescriptor new];
    desc.vertexFunction=[lib newFunctionWithName:@"a830_vertex_lit"];
    desc.fragmentFunction=[lib newFunctionWithName:@"a830_fragment_const_lut"];
    check(desc.vertexFunction && desc.fragmentFunction,"无法创建顶点或片元函数");
    desc.colorAttachments[0].pixelFormat=MTLPixelFormatBGRA8Unorm;
    struct Vertex {float pos[4],uv[2],rgba[4];};
    static_assert(sizeof(Vertex)==40);
    auto vd=[MTLVertexDescriptor vertexDescriptor];
    for(unsigned i=0;i<3;++i) {
        vd.attributes[i].bufferIndex=1;
        vd.attributes[i].offset=i==0?0:i==1?16:24;
        vd.attributes[i].format=i==1?MTLVertexFormatFloat2:MTLVertexFormatFloat4;
    }
    vd.layouts[1].stride=sizeof(Vertex);
    vd.layouts[1].stepFunction=MTLVertexStepFunctionPerVertex;
    desc.vertexDescriptor=vd;
    NSError *err=nil;
    auto pipe=[d newRenderPipelineStateWithDescriptor:desc error:&err];
    metalError(err);
    check(pipe && pipe.device==d,"渲染管线初始化失败");
    Vertex vertices[17]{};
    for(unsigned i:{0u,8u,16u}) {
        vertices[i]={{i==8?3.f:-1.f,i==16?3.f:-1.f,0.5f,1.f},{0,0},{0.25f,0.25f,0.25f,0}};
    }
    const uint16_t ids[3]={0,8,16};
    const float uni[20]={1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1, 1,1,1,1};
    auto vertex=shared(d,sizeof(vertices)),indices=shared(d,sizeof(ids)),uniform=shared(d,sizeof(uni));
    auto index=shared(d,sizeof(uint32_t));
    memcpy(vertex.contents,vertices,sizeof(vertices));
    memcpy(indices.contents,ids,sizeof(ids));
    memcpy(uniform.contents,uni,sizeof(uni));
    memset(index.contents,0,sizeof(uint32_t));
    cb=next(q);
    encoder=pass(cb,tex);
    [encoder setRenderPipelineState:pipe];
    [encoder setViewport:MTLViewport{0,0,width,height,0,1}];
    [encoder setScissorRect:MTLScissorRect{16,8,width-32,height-16}];
    [encoder setVertexBuffer:uniform offset:0 atIndex:0];
    [encoder setVertexBuffer:vertex offset:0 atIndex:1];
    [encoder setFragmentBuffer:index offset:0 atIndex:0];
    [encoder drawIndexedPrimitives:MTLPrimitiveTypeTriangle indexCount:3 indexType:MTLIndexTypeUInt16
                      indexBuffer:indices indexBufferOffset:0];
    [encoder endEncoding];
    submit(cb);
    readTexture(tex,true);
    puts("通过 4608 个着色像素和 3584 个裁剪外像素");
}

static void surface(id<MTLCommandQueue> q) {
    begin("新建私有 IOSurface，离屏清屏后从 CPU 映射验证");
    NSDictionary *opts=@{(__bridge NSString *)kIOSurfaceWidth:@(width),
        (__bridge NSString *)kIOSurfaceHeight:@(height),
        (__bridge NSString *)kIOSurfacePixelFormat:@(0x42475241u),
        (__bridge NSString *)kIOSurfaceBytesPerElement:@4,
        (__bridge NSString *)kIOSurfaceBytesPerRow:@(stride),
        (__bridge NSString *)kIOSurfaceAllocSize:@(stride*height)};
    IOSurfaceRef surf=IOSurfaceCreate((__bridge CFDictionaryRef)opts);
    check(surf && IOSurfaceGetBytesPerRow(surf)==stride && IOSurfaceGetAllocSize(surf)>=stride*height &&
          IOSurfaceGetWidth(surf)==width && IOSurfaceGetHeight(surf)==height,"IOSurface 分配或布局错误");
    check(!IOSurfaceLock(surf,0,nullptr) && IOSurfaceGetBaseAddress(surf),"无法准备 IOSurface");
    memset(IOSurfaceGetBaseAddress(surf),0xab,stride*height);
    check(!IOSurfaceUnlock(surf,0,nullptr),"IOSurface 写入解锁失败");
    auto tex=[q.device newTextureWithDescriptor:target() iosurface:surf plane:0];
    check(tex && tex.iosurface==surf,"导入的 IOSurface 身份不符");
    auto cb=next(q);
    auto enc=pass(cb,tex);
    [enc endEncoding];
    submit(cb);
    check(!IOSurfaceLock(surf,kIOSurfaceLockReadOnly,nullptr),"IOSurface CPU 只读锁失败");
    bool ok=pixels(static_cast<const uint8_t *>(IOSurfaceGetBaseAddress(surf)),stride,false);
    check(!IOSurfaceUnlock(surf,kIOSurfaceLockReadOnly,nullptr),"IOSurface 解锁失败");
    CFRelease(surf);
    check(ok,"IOSurface 读回不匹配或缓存不可见");
    puts("通过 IOSurface GPU 写入与 8192 个 CPU 可见像素");
}
#include "compose.inc"
static int selftest() {
    checkCompositeOracle();
    begin("仅验证 CPU 判定器，无 GPU 访问");
    Half result[(threads+64)*4];
    for(unsigned i=0;i<(threads+64)*4;++i) {
        // Reproduce both half-precision shader roundings independently.
        Half acc=std::fma(float(Half(value(i))),0.5f,0.25f);
        result[i]=i<threads*4?Half(std::fma(float(acc),1.25f,-0.125f)):Half(-99);
    }
    check(validCompute(result),"数值对照");
    result[0]=0;
    check(!validCompute(result),"漏判计算错误");
    result[0]=expected(0);result[threads*4]=0;
    check(!validCompute(result),"漏判越界写");
    // Derive the BGRA8 reference from the shader's RGBA LUT, not pixels().
    const float lut0[4]={0.11f,0.22f,0.33f,1}, lut7[4]={0.81f,0.92f,0.13f,1};
    const unsigned bgra[4]={2,1,0,3};
    uint8_t shaded[4];
    for(unsigned c=0;c<4;++c) {
        unsigned i=bgra[c];
        shaded[c]=uint8_t(std::lround((lut0[i]*(i==3?0.0f:0.25f)+lut7[i])*255));
    }
    uint8_t bytes[height][stride+8]{};
    constexpr uint8_t clear[4]={0,255,0,255};
    for(unsigned y=0;y<height;y++)for(unsigned x=0;x<width;x++) {
        bool inside=x>=16&&x<112&&y>=8&&y<56;
        memcpy(&bytes[y][4*x],inside?shaded:clear,4);
    }
    check(pixels(bytes[0],stride+8,true) && !pixels(bytes[0],stride+8,false),"像素对照");
    uint8_t &blue=bytes[8][16*4];
    blue=48;
    check(!pixels(bytes[0],stride+8,true),"漏判旧蓝通道错误");
    for(int delta:{-2,-1,0,1,2}) {
        blue=uint8_t(shaded[0]+delta);
        check(pixels(bytes[0],stride+8,true)==(abs(delta)<=1),"着色量化容差错误");
    }
    blue=shaded[0];
    bytes[height-1][stride-1]=0;
    check(!pixels(bytes[0],stride+8,true),"漏判末像素错误");
    puts("通过 CPU 自检，未加载插件，未运行物理 GPU");
    return 0;
}
static int run(int argc,char **argv) {
    if(argc==2 && mode(argv[1],"selftest"))return selftest();
    if(argc!=4)fail("用法：y700-metal-probe /路径/NativeAdrenoMetal.bundle /路径/a830_suite.metallib all|load|device|blit|compute|render|surface|compose|color|bc7",2);
    const char *kind=argv[3];
    bool all=mode(kind,"all");
    if(!all && !mode(kind,"load") && !mode(kind,"device") && !mode(kind,"blit") &&
       !mode(kind,"compute") && !mode(kind,"render") && !mode(kind,"surface") && !mode(kind,"compose") &&
       !mode(kind,"color") && !mode(kind,"bc7"))fail("未知模式",2);
    auto drv=plugin(absolute(argv[1]));
#ifndef OP1_SYSTEM
    if(mode(kind,"load"))return 0;
#endif
    auto d=physical(drv);
    if(mode(kind,"device")||mode(kind,"load"))return 0;
    begin("建立指定设备的命令队列");
    auto q=[d newCommandQueue];
    check(q && q.device==d,"未能创建指定设备的队列");
    if(all||mode(kind,"blit"))blit(q);
    if(all||mode(kind,"compute")||mode(kind,"render")||mode(kind,"compose")) {
        auto lib=suite(d,absolute(argv[2]));
        if(all||mode(kind,"compute"))compute(q,lib);
        if(all||mode(kind,"render"))render(q,lib);
        if(all||mode(kind,"compose"))compose(q,lib);
    }
    if(all||mode(kind,"surface"))surface(q);
    if(all||mode(kind,"color"))color(q);
    if(all||mode(kind,"bc7"))blocks(q);
    begin("释放测试资源");
    return 0;
}
}
int main(int argc,char **argv) {
    setbuf(stdout,nullptr);
    setbuf(stderr,nullptr);
    if(signal(SIGALRM,timeout)==SIG_ERR)fail("无法安装超时保护");
    alarm(25);
    @try {
        @autoreleasepool { run(argc,argv); }
    } @catch(NSException *) {
        fail("Objective-C 异常，未通过验收");
    }
    if(argc==4)printf("完成 %s%s\n",argv[3],mode(argv[3],"load")||mode(argv[3],"device")?"（未提交 GPU 工作）":"（仅本次所选负载）");
    alarm(0);
    return 0;
}
