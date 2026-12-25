// SPDX-License-Identifier: BSD-2-Clause-Patent
// The same class owns these fields in both DMA and GPIO operation.
namespace y7source {
void *Core::device(void *self) {
    return static_cast<ErhaiTouchHID *>(self)->pen;
}
bool Core::penBusy(void *self) {
    return static_cast<ErhaiTouchHID *>(self)->penReport[1] != 0;
}
int Core::rotation(void *self, uint64_t degrees) {
    return static_cast<ErhaiTouchHID *>(self)->requestRotation(degrees);
}
void Core::contacts(void *self, const y7::Finger *f, unsigned n) {
    InjectPoint pts[10]{};
    if (n > 10 || (n && !f)) return;
    for (unsigned i = 0; i < n; ++i)
        pts[i] = {f[i].id, f[i].palm != 0, f[i].x, f[i].y};
    static_cast<ErhaiTouchHID *>(self)->processContacts(pts, n);
}
void Core::deliver(void *self, const void *out) {
    if (out) static_cast<ErhaiTouchHID *>(self)->deliverNative(*static_cast<const NativeOut *>(out));
}
}
