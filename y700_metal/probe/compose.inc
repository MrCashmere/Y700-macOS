// SPDX-License-Identifier: LicenseRef-MITNC-1.0
// GPU producer -> padded IOSurface -> separate consumer queue -> CPU.
// All targets are allocated by this test. It never samples a screen or another process.
constexpr unsigned slots=3, frames=6, rowBytes=stride+256;
static MTLScissorRect patchAt(unsigned frame) {
    return {NSUInteger(3+frame*8),NSUInteger(5+frame*5),55,28};
}
static bool compositeMatches(const uint8_t *base,size_t pitch,unsigned frame) {
    if(!base || pitch<stride || frame>=frames)return false;
    auto r=patchAt(frame);
    for(unsigned y=0;y<height;++y) for(unsigned x=0;x<width;++x) {
        bool in=x>=r.x && x<r.x+r.width && y>=r.y && y<r.y+r.height;
        const uint8_t *p=base+y*pitch+4*x;
        int added=std::lround((double(x)+0.5)*0.0005*255.0);
        if(abs(int(p[0])-(in?54:0))>1 || abs(int(p[1])-(in?249:255))>1 ||
           abs(int(p[2])-(in?214:0)-added)>2 || p[3]!=255) return false;
    }
    return true;
}
static void checkCompositeOracle() {
    uint8_t frame[height][rowBytes]{},flipped[height][rowBytes]{};
    for(unsigned f=0;f<frames;++f) {
        auto r=patchAt(f);
        for(unsigned y=0;y<height;y++) for(unsigned x=0;x<width;x++) {
            bool in=x>=r.x && x<r.x+r.width && y>=r.y && y<r.y+r.height;
            auto p=frame[y]+4*x;
            p[0]=in?54:0; p[1]=in?249:255;
            p[2]=uint8_t((in?214:0)+int((x+0.5f)*0.1275f+0.5f)); p[3]=255;
        }
        for(unsigned other=0;other<frames;++other)
            check(compositeMatches(frame[0],rowBytes,other)==(f==other),"未正确区分各槽位的帧");
        for(unsigned axis=1;axis<=3;++axis) {
            for(unsigned y=0;y<height;y++) for(unsigned x=0;x<width;x++)
                memcpy(flipped[y]+4*x,frame[(axis&2)?height-1-y:y]+4*((axis&1)?width-1-x:x),4);
            check(!compositeMatches(flipped[0],rowBytes,f),"未检测到合成方向错误");
        }
    }
    for(unsigned y=0;y<height;y++)for(unsigned x=0;x<width;x++) {
        bool inside=x>=3 && x<58 && y>=5 && y<33;
        auto p=frame[y]+4*x;
        p[0]=inside?54:0; p[1]=inside?249:255;
        p[2]=uint8_t((inside?214:0)+int((x+0.5f)*0.1275f+0.5f)); p[3]=255;
    }
    check(compositeMatches(frame[0],rowBytes,0),"合成参考值");
    check(!compositeMatches(frame[0],rowBytes,3),"未检测到复用旧帧");
    check(!compositeMatches(frame[0],stride,0),"未检测到错误行距");
    frame[12][7*4]=214;
    check(!compositeMatches(frame[0],rowBytes,0),"未检测到通道错误");
}
static IOSurfaceRef newPlane() {
    NSDictionary *props=@{(__bridge NSString*)kIOSurfaceWidth:@(width),
        (__bridge NSString*)kIOSurfaceHeight:@(height),(__bridge NSString*)kIOSurfaceBytesPerRow:@(rowBytes),
        (__bridge NSString*)kIOSurfaceBytesPerElement:@4,(__bridge NSString*)kIOSurfacePixelFormat:@(0x42475241u),
        (__bridge NSString*)kIOSurfaceAllocSize:@(rowBytes*height)};
    IOSurfaceRef s=IOSurfaceCreate((__bridge CFDictionaryRef)props);
    check(s && IOSurfaceGetBytesPerRow(s)==rowBytes && IOSurfaceGetAllocSize(s)>=rowBytes*height,"合成表面布局");
    check(!IOSurfaceLock(s,0,nullptr)&&IOSurfaceGetBaseAddress(s),"合成表面初始化");
    memset(IOSurfaceGetBaseAddress(s),0x6d,rowBytes*height);
    check(!IOSurfaceUnlock(s,0,nullptr),"合成表面解锁");
    return s;
}
struct QuadPoint { float pos[4],uv[2],rgba[4]; };
static_assert(sizeof(QuadPoint)==40);
static id<MTLRenderPipelineState> newPlanePSO(id<MTLDevice> dev,id<MTLLibrary> lib,bool sample) {
    auto rd=[MTLRenderPipelineDescriptor new];
    rd.vertexFunction=[lib newFunctionWithName:@"a830_vertex_lit"];
    rd.fragmentFunction=[lib newFunctionWithName:sample?@"a830_fragment_lit":@"a830_fragment_const_lut"];
    check(rd.vertexFunction && rd.fragmentFunction,"合成着色器缺失");
    auto layout=[MTLVertexDescriptor vertexDescriptor];
    for(unsigned i=0;i<3;++i) {
        layout.attributes[i].bufferIndex=1;
        layout.attributes[i].offset=i==0?0:i==1?16:24;
        layout.attributes[i].format=i==1?MTLVertexFormatFloat2:MTLVertexFormatFloat4;
    }
    layout.layouts[1].stride=sizeof(QuadPoint);
    layout.layouts[1].stepFunction=MTLVertexStepFunctionPerVertex;
    rd.vertexDescriptor=layout;
    rd.colorAttachments[0].pixelFormat=MTLPixelFormatBGRA8Unorm;
    NSError *err=nil;
    auto pso=[dev newRenderPipelineStateWithDescriptor:rd error:&err];
    metalError(err);
    check(pso && pso.device==dev,"合成管线创建失败");
    return pso;
}
static void compose(id<MTLCommandQueue> producer,id<MTLLibrary> lib) {
    begin("双队列合成，三组 IOSurface 循环交接，行距 768 字节");
    auto d=producer.device;
    auto consumer=[d newCommandQueue];
    check(consumer && consumer!=producer && consumer.device==d,"无法建立第二条队列");
    auto produce=newPlanePSO(d,lib,false),sample=newPlanePSO(d,lib,true);
    IOSurfaceRef src[slots]{},dst[slots]{};
    id<MTLTexture> writers[slots]{},readers[slots]{},outputs[slots]{};
    auto rw=target(); rw.usage=MTLTextureUsageRenderTarget|MTLTextureUsageShaderRead;
    auto ro=target(); ro.usage=MTLTextureUsageShaderRead;
    for(unsigned i=0;i<slots;++i) {
        src[i]=newPlane(); dst[i]=newPlane();
        writers[i]=[d newTextureWithDescriptor:rw iosurface:src[i] plane:0];
        readers[i]=[d newTextureWithDescriptor:ro iosurface:src[i] plane:0];
        outputs[i]=[d newTextureWithDescriptor:target() iosurface:dst[i] plane:0];
        check(writers[i].iosurface==src[i] && readers[i].iosurface==src[i] &&
              outputs[i].iosurface==dst[i],"合成纹理身份不一致");
    }
    const uint16_t ids[3]={0,8,16};
    const float uni[20]={1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1, 1,1,1,1};
    auto uniform=shared(d,sizeof(uni)),index=shared(d,sizeof(ids)),selector=shared(d,sizeof(uint32_t));
    memcpy(uniform.contents,uni,sizeof(uni)); memcpy(index.contents,ids,sizeof(ids));
    memset(selector.contents,0,4);
    id<MTLBuffer> vertices[2]{};
    for(unsigned stage=0;stage<2;++stage) {
        QuadPoint a[17]{};
        float val=stage?1.f:0.25f;
        for(unsigned i:{0u,8u,16u})
            a[i]={{i==8?3.f:-1.f,i==16?3.f:-1.f,0.5f,1.f},{i==8?2.f:0.f,i==16?-1.f:1.f},
                  {val,val,val,stage?1.f:0.f}};
        vertices[stage]=shared(d,sizeof(a));
        memcpy(vertices[stage].contents,a,sizeof(a));
    }
    for(unsigned frame=0;frame<frames;++frame) @autoreleasepool {
        unsigned slot=frame%slots;
        alarm(25); // Two submissions per frame, each with a separate 10 s deadline.
        for(unsigned stage=0;stage<2;++stage) {
            auto cb=next(stage?consumer:producer);
            auto enc=pass(cb,stage?outputs[slot]:writers[slot]);
            [enc setRenderPipelineState:stage?sample:produce];
            [enc setViewport:MTLViewport{0,0,width,height,0,1}];
            [enc setVertexBuffer:uniform offset:0 atIndex:0];
            [enc setVertexBuffer:vertices[stage] offset:0 atIndex:1];
            if(stage) [enc setFragmentTexture:readers[slot] atIndex:0];
            else {
                [enc setScissorRect:patchAt(frame)];
                [enc setFragmentBuffer:selector offset:0 atIndex:0];
            }
            [enc drawIndexedPrimitives:MTLPrimitiveTypeTriangle indexCount:3 indexType:MTLIndexTypeUInt16
                           indexBuffer:index indexBufferOffset:0];
            [enc endEncoding];
            submit(cb); // Explicit retirement before sharing an IOSurface across queues.
        }
        check(!IOSurfaceLock(dst[slot],kIOSurfaceLockReadOnly,nullptr),"合成结果读取失败");
        const auto *ptr=static_cast<const uint8_t *>(IOSurfaceGetBaseAddress(dst[slot]));
        bool ok=compositeMatches(ptr,IOSurfaceGetBytesPerRow(dst[slot]),frame);
        check(!IOSurfaceUnlock(dst[slot],kIOSurfaceLockReadOnly,nullptr),"合成结果解锁失败");
        if(!ok) {
            fprintf(stderr,"失败 合成帧 %u 槽位 %u\n",frame+1,slot);
            fail("合成像素错误、读取旧帧或结果不可见");
        }
    }
    for(unsigned i=0;i<slots;++i) {CFRelease(src[i]); CFRelease(dst[i]);}
    puts("通过 双队列 6 帧合成、12 次提交和 49152 个像素读回");
}
