# SPDX-License-Identifier: LicenseRef-MITNC-1.1
"""Patch a separate, exact FC generated DP subtree; never changes the input."""
import hashlib, json, os, shutil
from pathlib import Path
HERE=Path(__file__).resolve().parent
G=Path('drivers/soc/display/NativeGopDisplay/NativeGopDisplay.cpp')
D=Path('drivers/soc/dp')
B=D/'Sm8750DpBridge.h'; H=D/'DpHotplug.h'; S=D/'Sm8750Dp.cpp'
PINS={G:'b8163ee9bd2099d0ddab36464e93b3314b360938bcf0c13ff34c468bc9acc922',
      S:'4f428907d6a7282f7292f122091341e5cbbbe2dc12c210d2af07267a3dd8bf4a',
      B:'f5f014ddc9bed96002688198f9be958d36d67e3dc83cd484379d9ab170224126',
      H:'35c1f6679ebbe9d0162378558c7779e231db2a84407b0fba1ff107691b1300dd'}
def sha(path):return hashlib.sha256(path.read_bytes()).hexdigest()
def one(src,a,b):
    if src.count(a)!=1:raise ValueError('unknown FC source: '+a[:70])
    return src.replace(a,b)
def stage(base,out):
    base=base.resolve(); out=Path(out)
    if out.exists() or out.is_symlink() or any(out.resolve().is_relative_to(p) for p in (base,HERE.parents[2])):raise ValueError('fresh external output required')
    if not all(sha(base/p)==h for p,h in PINS.items()):raise ValueError('require the exact v110 FC-generated display stage')
    if any(p.is_symlink() for p in base.rglob('*')):raise ValueError('links in source stage')
    # Verify the complete 129-file DP input, not only code-edit anchors: fixtures,
    # transitive copied headers, internal GOP, board geometry and license files count.
    files=sorted(p for p in base.rglob('*') if p.is_file())
    inventory=hashlib.sha256(b''.join(str(p.relative_to(base)).encode()+b'\0'+hashlib.sha256(p.read_bytes()).digest() for p in files)).hexdigest()
    # TM130 updated only DpuFlip.cpp/.h and the vblank race host fixture.
    # The 129-file contract remains exact; see source_repin_tm130.json.
    if len(files)!=129 or inventory!='86bcc01d14abe6ea81de42e1e2e6979119664ff1038023b919c4a0ec79edca3f':raise ValueError('FC DP subtree or tests differ from isolated baseline')
    shutil.copytree(base,out)
    shutil.copyfile(HERE/'Preferred.h',out/D/'FcPreferred.h')
    p=out/H; s=p.read_text()
    s=one(s,'namespace sm8750dp {','#include "FcPreferred.h"\nnamespace sm8750dp {')
    s=one(s,'  const DpExternalModes &modes() const {','  uint32_t preferredId() const {return status_==DpHotplugStatus::Active ? preferredId_ : 0;}\n  const DpExternalModes &modes() const {')
    s=one(s,'  DpExternalModes modes_{};','  uint32_t preferredId_=0;\n  DpExternalModes modes_{};')
    s=one(s,'    modes_ = {};','    modes_ = {};\n    preferredId_=0;')
    s=one(s,'    y700dp::filterModes(edid,training.link);','    const EdidMode descriptor=edid.modes[0];\n    y700dp::filterModes(edid,training.link);')
    p.write_text(one(s,'    modes_ = modes;','    preferredId_=fc120dp::preferred(descriptor,modes);\n    modes_ = modes;'))
    p=out/B;p.write_text(one(p.read_text(),'    bool catalog(erhaidpext::Catalog &out) const {','    uint32_t preferredId() const {return fLinkUp ? fHotplug.preferredId() : 0;}\n    bool catalog(erhaidpext::Catalog &out) const {'))
    p=out/S;s=one(p.read_text(),'    erhaidpext::Catalog next;','    erhaidpext::Catalog next;\n    uint32_t fcPreferred=0; // DP lock protects this mirror, not an operator override')
    s=one(s,'            const auto serial=s->menu.live.generation;', '''            // Sample the bridge only while the scan lock still owns it.
            const uint32_t preferred=s->bridge.preferredId();
            s->fcPreferred=current && !s->menu.changing() && s->menu.live.find(preferred) ? preferred : 0;
            const auto serial=s->menu.live.generation;''')
    s=one(s,'        if (name && name->isEqualTo("Y700DpModeActive")) {','''        const bool prefer=name && name->isEqualTo("Y700DpPreferred");
        if (prefer || (name && name->isEqualTo("Y700DpModeActive"))) {''')
    s=one(s,'id>UINT32_MAX || serial>UINT32_MAX || c || d)', 'id>UINT32_MAX || serial>UINT32_MAX || (prefer ? !c : bool(c)) || d)')
    s=one(s,'            IOLockUnlock(lock);\n            return ok ? kIOReturnSuccess : kIOReturnNotReady;', '''            const bool available=ok && (!prefer || (fcPreferred && menu.live.find(fcPreferred)));
            if (prefer) *static_cast<uint32_t*>(c)=available ? fcPreferred : 0;
            IOLockUnlock(lock);
            return available ? kIOReturnSuccess : kIOReturnNotReady;''')
    p.write_text(s)
    p=out/G;s=p.read_text()
    s=one(s,'        fCatalog = snapshot;', '''        fCatalog = snapshot;
        // Never infer EDID preference from FC's recovery-first menu. If the route
        // changes between polls the generation-bound DP service refuses this read.
        uint32_t native=0;
        const bool known=dp && dp->callPlatformFunction("Y700DpPreferred",false,
            reinterpret_cast<void*>(uintptr_t(snapshot.activeId)),reinterpret_cast<void*>(uintptr_t(snapshot.generation)),
            &native,nullptr)==kIOReturnSuccess && snapshot.find(native);
        setProperty("Y700DpPreferredTimingId",uint64_t(known ? native : 0),32);''')
    s=one(s,'    if (!online || attach) {','    if (!online || attach) {\n        setProperty("Y700DpPreferredTimingId",0ULL,32);')
    s=one(s,'        const bool shown = covered && !scaled && extCompressed(base,cursor,o,onPanel);','''        // A scaled UBWC frame cannot pass this FC8 path even when its fence
        // finishes. Retain the displayed frame; never requeue unchanged content.
        const bool permanentScaleRefusal=scaled;
        const bool shown = covered && !permanentScaleRefusal && extCompressed(base,cursor,o,onPanel);''')
    s=one(s,'        __atomic_store_n(&fUnfinished, !shown, __ATOMIC_RELEASE);','        __atomic_store_n(&fUnfinished, !shown && !permanentScaleRefusal, __ATOMIC_RELEASE);')
    p.write_text(s)
    return {str(p):{'before':h,'after':sha(out/p)} for p,h in PINS.items()}
