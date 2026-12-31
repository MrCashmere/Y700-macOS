// SPDX-License-Identifier: LicenseRef-MITNC-1.1
#pragma once
// DpHotplug includes this after DpExternalModes.h, before namespace sm8750dp.
// Preserve EDID's unmodified first detailed timing. FC deliberately moves
// CTA VIC16 to the head of the list as a *recovery*, not a native mode.
namespace fc120dp {
inline unsigned preferred(const sm8750dp::EdidMode& e,const sm8750dp::DpExternalModes& modes) {
  const auto& t=e.timing;
  if(!e.rgb || !t.separateSync || t.interlaced || !sm8750dp::validDpTiming(t) ||
     t.pixelKhz>UINT32_MAX/1000u || modes.count>modes.kMaxModes) return 0;
  unsigned found=0;
  for(size_t i=0;i<modes.count;++i){
    const auto& m=modes.modes[i]; const auto& h=m.horizontal; const auto& v=m.vertical;
    if(m.pixelHz!=t.pixelKhz*1000u || h.active!=t.hActive || v.active!=t.vActive ||
       h.total!=uint32_t(t.hActive)+t.hBlank || v.total!=uint32_t(t.vActive)+t.vBlank ||
       h.syncWidth!=t.hSyncWidth || v.syncWidth!=t.vSyncWidth || h.frontPorch!=t.hSyncOffset ||
       v.frontPorch!=t.vSyncOffset || h.backPorch!=t.hBlank-t.hSyncOffset-t.hSyncWidth ||
       v.backPorch!=t.vBlank-t.vSyncOffset-t.vSyncWidth ||
       h.positiveSync!=t.hSyncPositive || v.positiveSync!=t.vSyncPositive) continue;
    if(found) return 0;
    found=modes.timingId(i);
  }
  return found;
}
}
