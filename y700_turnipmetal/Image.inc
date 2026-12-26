// SPDX-License-Identifier: LicenseRef-MITNC-1.0
static y700frame::Image y700Image(const IOSurface *s) {
    using namespace y700frame;
    if (!s) return {Layout::linear};
    const auto format = ioSurfacePixelFormat(s);
    // Only a validated &BGA plane may cause dpuFlip to set the private V5 tag.
    if (format == kUbwc) return {};
    const auto count = ioSurfacePlaneCount(s);
    const auto type = count ? ioSurfaceCompressionTypeOfPlane(s, 0) : 0u;
    const bool lossless = format == gopcompose::kFormatBGRALossless;
    if (!lossless && type) return {};
    if (!lossless && format != gopcompose::kFormatBGRA) return {Layout::linear};
    const auto width = ioSurfaceWidth(s), height = ioSurfaceHeight(s);
    if (!count) {
        if (lossless) return {};
        return classify({ioSurfaceBaseOffset(s), width, height, ioSurfaceBytesPerRow(s),
                         4, 1, 0, 0, ioSurfaceAllocSize(s)});
    }
    if (count != 1) return {};
    const auto planeWidth = ioSurfacePlaneWidth(s, 0), planeHeight = ioSurfacePlaneHeight(s, 0);
    if (!width || !height || width > planeWidth || height > planeHeight) return {};
    const auto offset = ioSurfacePlaneOffset(s, 0);
    const auto pitch = ioSurfacePlaneBytesPerRow(s, 0);
    // Metal renders plane 0. For plain BGRA both the flip and CPU copy
    // use the top-level address and pitch. They must describe the same rows.
    if (!lossless && (offset != ioSurfaceBaseOffset(s) || pitch != ioSurfaceBytesPerRow(s)))
        return {};
    const auto bytesPerElement = ioSurfacePlaneBytesPerElement(s, 0);
    const auto elementWidth = ioSurfacePlaneElementWidth(s, 0);
    const auto elementHeight = ioSurfacePlaneElementHeight(s, 0);
    if (!bytesPerElement || bytesPerElement > UINT32_MAX || !elementWidth || !elementHeight ||
        elementWidth > UINT32_MAX / elementHeight)
        return {};
    // Metal chooses UBWC using the physical plane, including any padding.
    // Only verified rows can hold a smaller visible canvas at the same origin.
    const auto image = classify({offset, planeWidth, planeHeight, pitch, uint32_t(bytesPerElement),
                                 uint32_t(elementWidth * elementHeight), type, count, ioSurfaceAllocSize(s)});
    if (image.tiled() && (width != planeWidth || height != planeHeight)) return {};
    return image;
}
