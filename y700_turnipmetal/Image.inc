// SPDX-License-Identifier: LicenseRef-MITNC-1.0
static y700frame::Image y700Image(const IOSurface *s) {
    using namespace y700frame;
    if (!s) return {Layout::linear};
    const auto count = ioSurfacePlaneCount(s);
    const bool lossless = ioSurfacePixelFormat(s) == gopcompose::kFormatBGRALossless;
    if (!count) return lossless ? Image{} : Image{Layout::linear};
    const auto type = ioSurfaceCompressionTypeOfPlane(s, 0);
    if (!type) return {Layout::linear};
    if (!lossless || count != 1 || ioSurfacePlaneBytesPerElement(s, 0) != 4 ||
        ioSurfacePlaneElementWidth(s, 0) != 1 || ioSurfacePlaneElementHeight(s, 0) != 1 ||
        ioSurfaceWidth(s) != ioSurfacePlaneWidth(s, 0) || ioSurfaceHeight(s) != ioSurfacePlaneHeight(s, 0))
        return {};
    return classify({ioSurfacePlaneOffset(s, 0), ioSurfacePlaneWidth(s, 0), ioSurfacePlaneHeight(s, 0),
                     ioSurfacePlaneBytesPerRow(s, 0), 4, 1, type, count, ioSurfaceAllocSize(s)});
}
