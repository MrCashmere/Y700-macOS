// SPDX-License-Identifier: LicenseRef-MITNC-1.0
static y700frame::Image y700Image(const IOSurface *s) {
    using namespace y700frame;
    if (!s) return {Layout::linear};
    const auto count = ioSurfacePlaneCount(s);
    const bool lossless = ioSurfacePixelFormat(s) == gopcompose::kFormatBGRALossless;
    if (!count) return lossless ? Image{} : Image{Layout::linear};
    const auto type = ioSurfaceCompressionTypeOfPlane(s, 0);
    if (!type) return {Layout::linear};
    const auto bytesPerElement = ioSurfacePlaneBytesPerElement(s, 0);
    const auto elementWidth = ioSurfacePlaneElementWidth(s, 0);
    const auto elementHeight = ioSurfacePlaneElementHeight(s, 0);
    if (!lossless || count != 1 || !bytesPerElement || bytesPerElement > UINT32_MAX ||
        !elementWidth || !elementHeight || elementWidth > UINT32_MAX / elementHeight ||
        ioSurfaceWidth(s) != ioSurfacePlaneWidth(s, 0) || ioSurfaceHeight(s) != ioSurfacePlaneHeight(s, 0))
        return {};
    const auto elementPixels = uint64_t(elementWidth) * elementHeight;
    if (elementPixels > UINT32_MAX) return {};
    return classify({ioSurfacePlaneOffset(s, 0), ioSurfacePlaneWidth(s, 0), ioSurfacePlaneHeight(s, 0),
                     ioSurfacePlaneBytesPerRow(s, 0), uint32_t(bytesPerElement), uint32_t(elementPixels),
                     type, count, ioSurfaceAllocSize(s)});
}
