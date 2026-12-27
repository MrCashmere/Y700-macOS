// SPDX-License-Identifier: BSD-2-Clause-Patent
// Use the layout, writer and reader of the actual driver with a CPU buffer.
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#include <algorithm>
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <map>
#include "Layout.inc"

@interface Array : NSObject
@property NSUInteger argumentIndexStride;
@property NSUInteger arrayLength;
@property NSUInteger stride;
@property MTLDataType elementType;
@property MTLStructType *elementStructType;
@property MTLArrayType *elementArrayType;
@property MTLPointerType *elementPointerType;
@end
@implementation Array
@end

@interface Storage : NSObject
@property void *contents;
@end
@implementation Storage
@end

@interface Layout : NSObject {
@public
    ArgumentsByIndex _arguments;
}
@end
@implementation Layout
#include "Offsets.inc"
#include "Read.inc"
@end

@interface Encoder : NSObject {
@public
    Layout *_arguments;
    char *_contents;
}
@end
@implementation Encoder
#include "Writes.inc"
@end

int main() {
    @autoreleasepool {
        for (NSUInteger stride : {0u, 1u, 3u}) {
            Array *array = [Array new];
            array.arrayLength = 4;
            array.argumentIndexStride = stride;
            array.stride = 16;
            array.elementType = MTLDataTypePointer;
            Layout *layout = [Layout new];
            const auto shape = listValue(MTLDataTypeArray, 16, 5, nil, (MTLArrayType *)array, nil, layout->_arguments);
            assert(shape.size == 64 && shape.align == 8 && layout->_arguments.size() == 4);
            uint64_t bytes[12];
            std::fill_n(bytes, 12, UINT64_MAX);
            Storage *storage = [Storage new];
            storage.contents = bytes;
            Encoder *encoder = [Encoder new];
            encoder->_arguments = layout;
            encoder->_contents = reinterpret_cast<char *>(bytes + 1);
            for (NSUInteger i = 0; i < 4; i++)
                [encoder write:0x10010 + 256*i atIndex:5 + i*(stride ? stride : 1)];
            [encoder write:0 atIndex:4];
            for (NSUInteger i = 0; i < 4; i++) {
                const NSUInteger k = 5 + i*(stride ? stride : 1);
                assert(bytes[3 + 2*i] == 0x10010 + 256*i && bytes[4 + 2*i] == UINT64_MAX);
                assert([layout referenceAtIndex:k inIndirectArgumentBuffer:(id<MTLBuffer>)storage atOffset:8] == bytes[3 + 2*i]);
            }
            assert(bytes[0] == UINT64_MAX && bytes[1] == UINT64_MAX && bytes[2] == UINT64_MAX && bytes[11] == UINT64_MAX);
            assert([layout referenceAtIndex:4 inIndirectArgumentBuffer:(id<MTLBuffer>)storage atOffset:8] == 0);
        }
    }
    puts("PASS descriptor array slots, explicit stride, padded writes, readback and untouched guards");
}
