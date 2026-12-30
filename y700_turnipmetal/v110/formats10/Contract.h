// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#pragma once
#if !defined(Y700_FORMAT_HOST_REPLAY) || defined(KERNEL) || defined(__KERNEL__)
#error "FC10 experiment: typed fixtures do not establish target producer provenance"
#endif
#include <stdint.h>
namespace experiment {
enum class Depth : uint8_t { unknown, rows8, ubwc8, ubwc10 };
enum class Producer : uint8_t { absent, source101, source110 };
struct Identity {
  uint64_t object=0, generation=0;
  constexpr bool valid() const {return object&&generation;}
  constexpr bool operator==(const Identity &b) const {return object==b.object&&generation==b.generation;}
};
struct Claim {
  Identity object{};
  Producer producer=Producer::absent;
  Depth samples=Depth::unknown;
};
// Host fixture metadata only. No IOSurface flag, user property or clearable
// global version is treated as producer proof. The real FC has no supplier
// for this contract, so this header is deliberately target-ineligible.
constexpr bool admitted(Identity expected, bool tiled, const Claim &claim) {
  if(!expected.valid() || !(claim.object==expected)) return false;
  if(claim.producer!=Producer::source101 && claim.producer!=Producer::source110)return false;
  if(!tiled)return claim.samples==Depth::rows8;
  return (claim.producer==Producer::source101 && claim.samples==Depth::ubwc8) ||
         (claim.producer==Producer::source110 && claim.samples==Depth::ubwc10);
}
constexpr bool compressed(Depth x){return x==Depth::ubwc8||x==Depth::ubwc10;}
constexpr uint32_t word(uint32_t plain,Depth sample,uint32_t mask,uint32_t tile,uint32_t dx){
    return compressed(sample) ? ((plain & ~(mask|dx))|tile|(sample==Depth::ubwc10?dx:0u)) : plain;
}
}
