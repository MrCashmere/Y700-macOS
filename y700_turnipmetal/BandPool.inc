// SPDX-License-Identifier: BSD-2-Clause-Patent
// Only the copy thread reserves space. Each compose joins all its workers
// before the next job or stopCopies can reuse or release their storage.
struct NativeGopDisplay::BandPool {
    static constexpr unsigned limit = 3 * 6;  // Plan::rect and the copy-threads limit
    BandWork works[limit];
    BandResult results[limit];
    size_t bytes;
};

NativeGopDisplay::BandPool *NativeGopDisplay::reserveBands(const gopcompose::Plan &plan,
                                                           unsigned workers, uint32_t scaledWidth)
{
    unsigned count = 0;
    for (unsigned i = 0; i < plan.count; ++i) {
        const auto &r = plan.rect[i];
        count += gopcopy::sliceCount(r.y, int32_t(r.bottom()), workers);
    }
    if (!count || count > BandPool::limit) return nullptr;

    // readFramebuffer and openSource bound both widths to 16384. Each band
    // gets a raw row, two BGRA lines, and (only for scaling) two source rows
    // and an output-width axis map. Start the next raw row on an 8-byte boundary.
    const size_t width = fVideo.v_width;
    const size_t raw = (width > scaledWidth ? width : scaledWidth) * 8;
    const size_t map = scaledWidth ? width * sizeof(gopscale::Axis) : 0;
    const size_t stride = (raw + width * 8 + size_t(scaledWidth) * 8 + map + 7) & ~size_t(7);
    const size_t bytes = sizeof(BandPool) + count * stride;
    static_assert(__is_trivially_destructible(BandPool) && sizeof(BandPool) % 8 == 0);
    if (!fBands || fBands->bytes < bytes) {
        void *storage = IOMalloc(bytes);
        if (!storage) return nullptr;
        if (fBands) IOFree(fBands, fBands->bytes);
        fBands = ::new (storage) BandPool{};
        fBands->bytes = bytes;
    }
    auto *row = reinterpret_cast<uint8_t *>(fBands + 1);
    for (unsigned i = 0; i < count; ++i, row += stride) {
        fBands->results[i] = {};
        auto &w = fBands->works[i];
        w.scratch = row;
        w.line = reinterpret_cast<uint32_t *>(row + raw);
        w.overlayScratch = w.line + width;
        w.scaleRows = scaledWidth ? w.overlayScratch + width : nullptr;
        w.xmap = scaledWidth ? reinterpret_cast<gopscale::Axis *>(w.scaleRows + 2 * scaledWidth) : nullptr;
    }
    return fBands;
}

void NativeGopDisplay::releaseBands()
{
    if (fBands) IOFree(fBands, fBands->bytes);
    fBands = nullptr;
}
