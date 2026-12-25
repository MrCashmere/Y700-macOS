// SPDX-License-Identifier: LicenseRef-MITNC-1.0
// Inside NativeGopDisplay::shotRead. Export metadata followed by tiled pixels.
// The client must never attempt to unpack this stream as ordinary BGRA rows.
    const auto image = y700Image(reinterpret_cast<const IOSurface *>(surface));
    if (stride & y700shot::tagged) {
        static_assert(GOP_SHOT_UBWC == y700frame::kUbwc && GOP_SHOT_PAYLOAD == y700shot::payload);
        if (!map || !map->getVirtualAddress() ||
            !y700shot::matches(image, map->getLength(), offset, stride, width, height)) return EINVAL;
        auto *req = read->req;
        constexpr size_t size = sizeof(GopShotHeader) + y700shot::payload;
        if (!req->oldptr) return SYSCTL_OUT(req, nullptr, size);
        if (req->oldidx > req->oldlen || req->oldlen - req->oldidx < size) return ENOMEM;
        const auto *bytes = reinterpret_cast<const uint8_t *>(map->getVirtualAddress()) + offset;
        const bool cached = (map->getMapOptions() & kIOMapCacheMask) == kIOMapCopybackCache;
        read->header = {GOP_SHOT_VERSION, width, height, GOP_SHOT_UBWC, GOP_SHOT_FLIP, 0};
        int error = SYSCTL_OUT(req, &read->header, sizeof read->header);
        size_t at = 0;
        while (!error && at < y700shot::payload) {
            const size_t left = y700shot::payload - at;
            const size_t n = left < GOP_SHOT_CHUNK_BYTES ? left : GOP_SHOT_CHUNK_BYTES;
            if (cached) invalidateForRead(bytes + at, n);
            error = SYSCTL_OUT(req, bytes + at, n);
            if (!error) at += n;
        }
        if (read->pixelBytes) *read->pixelBytes = at;
        return error;
    }
    if (image.layout != y700frame::Layout::linear) return ENOTSUP;
