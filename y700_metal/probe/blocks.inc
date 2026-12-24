// SPDX-License-Identifier: LicenseRef-MITNC-1.0
// The host mock cannot execute a row copy. Check the real GPU path on device.
static void blocks(id<MTLCommandQueue> q) {
    begin("BC7 非对齐缓冲区与子矩形复制");
    auto d=q.device;
    auto desc=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBC7_RGBAUnorm
                                 width:32 height:16 mipmapped:NO];
    desc.storageMode=MTLStorageModeShared;
    auto a=[d newTextureWithDescriptor:desc], b=[d newTextureWithDescriptor:desc];
    check(a && b && a.device==d && b.device==d,"BC7 纹理不可用");
    auto src=shared(d,514), dst=shared(d,514);
    auto in=static_cast<uint8_t *>(src.contents), out=static_cast<uint8_t *>(dst.contents);
    for(unsigned i=0;i<514;i++) in[i]=uint8_t(i*7+3+(i>>8));
    memset(out,0xcd,514);
    auto cb=next(q);
    auto e=[cb blitCommandEncoder];
    check(e!=nil,"BC7 命令编码失败");
    [e copyFromBuffer:src sourceOffset:1 sourceBytesPerRow:128 sourceBytesPerImage:512
        sourceSize:MTLSizeMake(32,16,1) toTexture:a destinationSlice:0 destinationLevel:0
        destinationOrigin:MTLOriginMake(0,0,0)];
    [e copyFromTexture:a sourceSlice:0 sourceLevel:0 sourceOrigin:MTLOriginMake(4,4,0)
        sourceSize:MTLSizeMake(16,8,1) toTexture:b destinationSlice:0 destinationLevel:0
        destinationOrigin:MTLOriginMake(8,4,0)];
    [e copyFromTexture:a sourceSlice:0 sourceLevel:0 sourceOrigin:MTLOriginMake(0,0,0)
        sourceSize:MTLSizeMake(32,16,1) toBuffer:dst destinationOffset:1
        destinationBytesPerRow:128 destinationBytesPerImage:512];
    [e endEncoding];
    submit(cb);
    check(out[0]==0xcd && out[513]==0xcd && !memcmp(in+1,out+1,512),"BC7 回读不一致或越界");
    uint8_t sub[128]={};
    [b getBytes:sub bytesPerRow:64 fromRegion:MTLRegionMake2D(8,4,16,8) mipmapLevel:0];
    for(unsigned row=0;row<2;row++)check(!memcmp(sub+row*64,in+1+128*(row+1)+16,64),"BC7 子矩形错位");
    puts("通过 BC7 非对齐回读、保护区与子矩形");
}
