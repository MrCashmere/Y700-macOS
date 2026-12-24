// SPDX-License-Identifier: LicenseRef-MITNC-1.0
// Exercise the same two AIR functions used by the compositor. Use test textures
// only. This does not test WindowServer, IOSurface ownership or event timing.
static void color(id<MTLCommandQueue> q) {
    begin("双平面 YCbCr 转色着色器");
    auto d=q.device;
    auto bytes=dispatch_data_create(kNmV2YCbCr2PMetallib,kNmV2YCbCr2PMetallibSize,
                                    nullptr,DISPATCH_DATA_DESTRUCTOR_DEFAULT);
    NSError *err=nil;
    auto lib=[d newLibraryWithData:bytes error:&err];
    check(lib && !err,"颜色着色器加载失败");
    auto sd=[MTLSamplerDescriptor new];
    sd.minFilter=sd.magFilter=MTLSamplerMinMagFilterLinear;
    sd.sAddressMode=sd.tAddressMode=MTLSamplerAddressModeClampToEdge;
    auto sampler=[d newSamplerStateWithDescriptor:sd];
    check(sampler!=nil,"采样器创建失败");
    constexpr unsigned w=128,h=64;
    for(unsigned bits : {8u,10u}) {
        const bool ten=bits==10;
        auto texture=[&](MTLPixelFormat fmt,unsigned width,unsigned height,MTLTextureUsage usage) {
            auto desc=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:fmt
                                     width:width height:height mipmapped:NO];
            desc.usage=usage;
            desc.storageMode=MTLStorageModeShared;
            auto t=[d newTextureWithDescriptor:desc];
            check(t && t.device==d,"无法分配双平面测试纹理");
            return t;
        };
        auto y=texture(ten?MTLPixelFormatR16Unorm:MTLPixelFormatR8Unorm,w,h,MTLTextureUsageShaderRead);
        auto uv=texture(ten?MTLPixelFormatRG16Unorm:MTLPixelFormatRG8Unorm,w/2,h/2,MTLTextureUsageShaderRead);
        auto dst=texture(ten?MTLPixelFormatRGB10A2Unorm:MTLPixelFormatRGBA8Unorm,w,h,MTLTextureUsageRenderTarget);
        auto pd=[MTLRenderPipelineDescriptor new];
        pd.vertexFunction=[lib newFunctionWithName:@"nm_ycbcr_vs"];
        pd.fragmentFunction=[lib newFunctionWithName:@"nm_ycbcr_fs"];
        pd.colorAttachments[0].pixelFormat=dst.pixelFormat;
        auto pipeline=[d newRenderPipelineStateWithDescriptor:pd error:&err];
        check(pipeline && !err,"转换管线创建失败");
        // Four vertical bands, studio-range BT.601. The 10-bit plane stores code<<6.
        constexpr uint8_t levels[]={16,126,235,81};
        uint8_t yBytes[w*h*2]={},uvBytes[w*h]={};
        unsigned step=ten?2:1;
        for(unsigned i=0;i<w*h;i++) {
            const unsigned band=(i%w)/(w/4);
            yBytes[i*step+step-1]=levels[band];
            if(i<w*h/2) uvBytes[i*step+step-1]=band==3?(i%2?240:90):128;
        }
        [y replaceRegion:MTLRegionMake2D(0,0,w,h) mipmapLevel:0 withBytes:yBytes bytesPerRow:w*step];
        [uv replaceRegion:MTLRegionMake2D(0,0,w/2,h/2) mipmapLevel:0 withBytes:uvBytes bytesPerRow:w*step];
        float top=ten?1023.f:255.f, factor=ten?4.f:1.f;
        const float params[12]={16*factor/top,top/(219*factor),128*factor/top,top/(224*factor),
            1.402f,-.344136f,-.714136f,1.772f,ten?65535.f/(1023*64):1.f,0,0,0};
        auto rp=[MTLRenderPassDescriptor renderPassDescriptor];
        rp.colorAttachments[0].texture=dst;
        rp.colorAttachments[0].loadAction=MTLLoadActionDontCare;
        rp.colorAttachments[0].storeAction=MTLStoreActionStore;
        auto cb=next(q);
        auto e=[cb renderCommandEncoderWithDescriptor:rp];
        check(e!=nil,"转色渲染编码失败");
        [e setRenderPipelineState:pipeline];
        [e setFragmentTexture:y atIndex:0];
        [e setFragmentTexture:uv atIndex:1];
        [e setFragmentSamplerState:sampler atIndex:0];
        [e setFragmentBytes:params length:sizeof(params) atIndex:0];
        [e drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
        [e endEncoding];
        submit(cb);
        uint32_t pixels[w*h]={};
        [dst getBytes:pixels bytesPerRow:w*4 fromRegion:MTLRegionMake2D(0,0,w,h) mipmapLevel:0];
        unsigned checked=0;
        for(unsigned i=0;i<w*h;i++) {
            unsigned x=i%w,band=x/32;
            if(x%32<2 || x%32>=30) continue; // avoid chroma interpolation at edges
            for(unsigned c=0;c<3;c++) {
                float expected=band==3?(c?0.f:1.f):(levels[band]-16.f)/219.f;
                int got=(pixels[i]>>(bits*c))&((1u<<bits)-1u);
                if(std::abs(got-expected*top)>(ten?6.f:2.f)) {
                    fprintf(stderr,"YCbCr %u-bit pixel=%u channel=%u value=%d target=%.1f\n",
                            bits,i,c,got,expected*top);
                    fail("转色像素值超差");
                }
            }
            ++checked;
        }
        printf("PASS YCbCr %u-bit color bars, %u pixels\n",bits,checked);
    }
}
