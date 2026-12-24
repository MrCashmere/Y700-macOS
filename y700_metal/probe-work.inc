// SPDX-License-Identifier: LicenseRef-MITNC-1.0
// Shared exactly by the standalone probe and the negative-control simulation.
static int g5Workload(id<MTLDevice> dev, const char *mode, int (*error)(const char *)) {
    if(!strcmp(mode,"compute")) {
        NSString *src=@"#include <metal_stdlib>\nusing namespace metal;\n"
            @"kernel void g5_cs(device uint *out [[buffer(0)]], uint i [[thread_position_in_grid]])"
            @"{ out[i] = i*37u + 19u; }";
        NSError *err=nil;
        id<MTLLibrary> lib=[dev newLibraryWithSource:src options:nil error:&err];
        id<MTLFunction> fn=[lib newFunctionWithName:@"g5_cs"];
        if(!fn || err) return error("MSL library");
        id<MTLComputePipelineState> state=[dev newComputePipelineStateWithFunction:fn error:&err];
        if(!state || err || state.maxTotalThreadsPerThreadgroup<64) return error("CS pipeline");
        id<MTLBuffer> data=[dev newBufferWithLength:256 options:MTLResourceStorageModeShared];
        if(!data.contents) return error("CS result buffer");
        memset(data.contents,0,256);
        id<MTLCommandQueue> queue=[dev newCommandQueue];
        id<MTLCommandBuffer> commands=[queue commandBuffer];
        id<MTLComputeCommandEncoder> cs=[commands computeCommandEncoder];
        if(!cs) return error("CS encoder");
        [cs setComputePipelineState:state];
        [cs setBuffer:data offset:0 atIndex:0];
        [cs dispatchThreadgroups:MTLSizeMake(1,1,1) threadsPerThreadgroup:MTLSizeMake(64,1,1)];
        [cs endEncoding];
        [commands commit];
        for(int i=0;i<500 && commands.status<MTLCommandBufferStatusCompleted;i++) usleep(10000);
        if(commands.status!=MTLCommandBufferStatusCompleted || commands.error) return error("CS completion");
        for(uint32_t i=0;i<64;i++) if(((uint32_t*)data.contents)[i]!=i*37u+19u) return error("CS readback");
        puts("PASS A830 compute 64/64");
        return 0;
    }
    if(strcmp(mode,"render"))return 0;
    MTLTextureDescriptor *desc=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm width:64 height:64 mipmapped:NO];
    desc.storageMode=MTLStorageModeShared;
    desc.usage=MTLTextureUsageRenderTarget;
    id<MTLTexture> tex=[dev newTextureWithDescriptor:desc];
    id<MTLCommandQueue> q=[dev newCommandQueue];
    id<MTLCommandBuffer> cb=[q commandBuffer];
    if(!tex || !cb)return error("offscreen target or queue");
    MTLRenderPassDescriptor *pass=[MTLRenderPassDescriptor renderPassDescriptor];
    pass.colorAttachments[0].texture=tex;
    pass.colorAttachments[0].loadAction=MTLLoadActionClear;
    pass.colorAttachments[0].clearColor=MTLClearColorMake(1,0,0,1);
    pass.colorAttachments[0].storeAction=MTLStoreActionStore;
    id<MTLRenderCommandEncoder> enc=[cb renderCommandEncoderWithDescriptor:pass];
    if(!enc)return error("encoder");
    [enc endEncoding];
    [cb commit];
    for(int i=0;i<500 && cb.status<MTLCommandBufferStatusCompleted;i++)usleep(10000);
    if(cb.status!=MTLCommandBufferStatusCompleted || cb.error)return error("completion");
    uint32_t pixels[64*64]={};
    [tex getBytes:pixels bytesPerRow:256 fromRegion:MTLRegionMake2D(0,0,64,64) mipmapLevel:0];
    for(auto pixel:pixels)if(pixel!=0xffff0000u)return error("BGRA pixels");
    puts("PASS offscreen clear, completion and 4096 red pixels");
    return 0;
}
