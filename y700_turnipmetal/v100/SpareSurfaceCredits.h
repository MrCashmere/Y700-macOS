// SPDX-License-Identifier: LicenseRef-MITNC-1.0
// FC-owned bounded tracking of already requested spare RAW surfaces.
// Semantics reviewed against OnePlus v1.0.0 4c19514, Video VT host (BSD).
#pragma once
namespace y700::video {
template<unsigned Limit> class SpareSurfaceCredits {
  unsigned count=0;
public:
  bool offer() { if(count>=Limit)return false; ++count; return true; }
  bool available() const { return count!=0; }
  unsigned size() const { return count; }
  // Tiles and explicit no-picture requests need their own RAW path.
  bool claim(bool needsPicture) { if(!needsPicture || !count)return false; --count; return true; }
  void clear() { count=0; }
};
}
