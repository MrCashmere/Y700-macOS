// SPDX-License-Identifier: LicenseRef-MITNC-1.0
// Isolated-process probe. Never registers a system Metal plugin or modifies the display.
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#import <IOKit/IOKitLib.h>
#import <objc/runtime.h>
#include <dlfcn.h>
#include <cstdio>
#include <cstring>
#include <unistd.h>
#include "air_to_nir/air_to_nir_cabi.h"
#include "nm_ycbcr_2p_metallib.h"
@protocol G5DeviceInit
- (instancetype)initWithAcceleratorPort:(io_service_t)port;
@end
static int error(const char *msg) { fprintf(stderr,"FAIL %s\n",msg); return 1; }
#include "probe-work.inc"
int main(int argc, char **argv) {
    @autoreleasepool {
        bool suite = argc == 5 && !strcmp(argv[2],"suite");
        if (!suite && (argc!=3 || (strcmp(argv[2],"load") && strcmp(argv[2],"device") && strcmp(argv[2],"compute") && strcmp(argv[2],"render"))))
            return error("usage: g5-probe <bundle> load|device|compute|render|suite <mtlb> <output-dir>");
        setbuf(stdout,nullptr);
        NSString *path = [[NSString stringWithUTF8String:argv[1]] stringByStandardizingPath];
        if (![path isAbsolutePath] || getenv("NATIVE_ADRENO_METAL_FORCE_PUBLISH")) return error("use absolute path and normal discovery");
        if (![[NSFileManager defaultManager] isReadableFileAtPath:[[path stringByDeletingPathExtension] stringByAppendingPathExtension:@"publish"]]) return error("missing publish marker");
        if (objc_lookUpClass("NativeAdrenoMetalDevice")) return error("another backend already loaded");
        NSBundle *bundle=[NSBundle bundleWithPath:path];
        if (!bundle || ![bundle.executablePath length] ||
            ![bundle.bundleIdentifier isEqualToString:@"org.erhai.NativeAdrenoMetal"] ||
            ![[bundle objectForInfoDictionaryKey:@"NSPrincipalClass"] isEqualToString:@"NativeAdrenoMetalDevice"]) return error("bundle executable");
        void *handle=dlopen(bundle.executablePath.fileSystemRepresentation, RTLD_NOW|RTLD_LOCAL);
        if(!handle) return error(dlerror());
        Class cls=objc_lookUpClass("NativeAdrenoMetalDevice");
        const char *image=cls?class_getImageName(cls):nullptr;
        if (!cls || bundle.principalClass != cls) return error("NSBundle principal class");
        if(!image || ![[[NSString stringWithUTF8String:image] stringByResolvingSymlinksInPath]
                          isEqualToString:[bundle.executablePath stringByResolvingSymlinksInPath]] ||
           ![cls instancesRespondToSelector:@selector(initWithAcceleratorPort:)]) return error("wrong principal class");
        puts("PASS local plugin image and entry");
        auto create=(decltype(&nm_air_compiler_create))dlsym(handle,"nm_air_compiler_create");
        auto supports=(uint32_t (*)(uint32_t))dlsym(handle,"nm_pm4_a740_supports_chip");
        auto destroy=(decltype(&nm_air_compiler_destroy))dlsym(handle,"nm_air_compiler_destroy");
        NmAirCompiler *compiler=nullptr;
        if(!create || !supports || !destroy || create(0x44050001,&compiler)!=NM_AIR_OK ||
            !compiler || !supports(0x44050001) || supports(0xdeadbeef)) return error("A830 compiler");
        auto backend=(decltype(&nm_air_compiler_has_mesa_backend))dlsym(handle,"nm_air_compiler_has_mesa_backend");
        auto compile=(decltype(&nm_air_compile))dlsym(handle,"nm_air_compile");
        auto release=(decltype(&nm_air_shader_free))dlsym(handle,"nm_air_shader_free");
        if(!backend || !compile || !release || backend(compiler)!=1) return error("missing Mesa");
        if(suite) {
            NSData *data=[NSData dataWithContentsOfFile:[NSString stringWithUTF8String:argv[3]]];
            if(!data.length) return error("missing suite MTLB");
            const struct {const char *name; uint32_t stage;} specs[] = {
                {"a830_compute_fp16_fma",NM_AIR_STAGE_COMPUTE},
                {"a830_compute_shared_subgroup",NM_AIR_STAGE_COMPUTE},
                {"a830_vertex_lit",NM_AIR_STAGE_VERTEX},
                {"a830_fragment_lit",NM_AIR_STAGE_FRAGMENT},
                {"a830_fragment_const_lut",NM_AIR_STAGE_FRAGMENT},
                {"nm_ycbcr_vs",NM_AIR_STAGE_VERTEX},
                {"nm_ycbcr_fs",NM_AIR_STAGE_FRAGMENT}
            };
            for (auto sp:specs) {
                NmAirCompileRequest req{};
                bool color=strncmp(sp.name,"nm_ycbcr_",9)==0;
                req.metallib_bytes=color ? kNmV2YCbCr2PMetallib : (const uint8_t *)data.bytes;
                req.metallib_size=color ? kNmV2YCbCr2PMetallibSize : data.length;
                req.function_name=sp.name;
                req.flags=NM_AIR_FLAG_ALLOW_FP16|NM_AIR_FLAG_BINDLESS|NM_AIR_FLAG_VERIFY_MTLB_SHA;
                if(sp.stage==NM_AIR_STAGE_COMPUTE) {
                    req.local_size_override[0]=64;
                    req.local_size_override[1]=req.local_size_override[2]=1;
                }
                NmAirCompiledShader shader{};
                auto result=compile(compiler,&req,&shader);
                if(result!=NM_AIR_OK || shader.reflection.stage!=sp.stage || !shader.ir3_bytes ||
                   shader.ir3_byte_count<16 || shader.ir3_byte_count%8 ||
                   shader.reflection.binary_bytes!=shader.ir3_byte_count ||
                   shader.reflection.chip_id!=0x44050001) {
                    fprintf(stderr,"FAIL %s AIR %d chip=%08x %s\n",sp.name,result,shader.reflection.chip_id,
                            shader.error_detail_utf8 ?: "");
                    release(&shader);
                    destroy(compiler);
                    return 1;
                }
                NSString *file=[[NSString stringWithUTF8String:argv[4]] stringByAppendingPathComponent:
                                [NSString stringWithFormat:@"%s.bin",sp.name]];
                NSData *binary=[NSData dataWithBytes:shader.ir3_bytes length:shader.ir3_byte_count];
                release(&shader);
                if(![binary writeToFile:file atomically:YES]) return error("writing IR3");
                printf("PASS %s IR3 %lu bytes\n",sp.name,(unsigned long)binary.length);
            }
        }
        destroy(compiler);
        puts("PASS A830 AIR compiler initialization");
        if(suite || !strcmp(argv[2],"load"))return 0;
        io_service_t provider=IOServiceGetMatchingService(kIOMainPortDefault,IOServiceMatching("NativeAdrenoGpuPublished"));
        if(!provider) return error("Y700 provider missing");
        io_registry_entry_t port=IO_OBJECT_NULL;
        io_iterator_t it=IO_OBJECT_NULL;
        if(IORegistryEntryGetChildIterator(provider,kIOServicePlane,&it)==KERN_SUCCESS) {
            io_registry_entry_t child=IO_OBJECT_NULL;
            while((child=IOIteratorNext(it))) {
                if(IOObjectConformsTo(child,"AGXAccelerator")){port=child;break;}
                IOObjectRelease(child);
            }
            IOObjectRelease(it);
        }
        IOObjectRelease(provider);
        if(!port)return error("Adreno accelerator missing");
        id<MTLDevice> dev=(id<MTLDevice>)[(id<G5DeviceInit>)[cls alloc] initWithAcceleratorPort:port];
        IOObjectRelease(port);
        if(!dev || ![dev.name containsString:@"Adreno 830"]) return error("physical device init");
        puts("PASS A830 device");
        return g5Workload(dev,argv[2],error);
    }
}
