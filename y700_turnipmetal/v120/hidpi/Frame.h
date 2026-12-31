// SPDX-License-Identifier: LicenseRef-MITNC-1.1
// Portable FC8 offscreen transaction. This is NOT a hardware presenter. The
// slot owner supplies never-visible private storage, and must perform the last
// compare-and-present under its own gate/lock (a preflight check is not enough).
#pragma once
#include "GopScale.h"
#include "DisplayCopy.h"
namespace fc120dp {
struct Size { uint32_t w,h; constexpr bool operator==(const Size&)const=default; };
struct Ticket { uint32_t generation,physical; uint64_t frame; constexpr bool operator==(const Ticket&)const=default; };
enum class Format { LinearBGRA8, Tiled, Compressed10, NV12 };
struct Inputs { const uint8_t* data; uint64_t length,stride; Size size; Format format; };
struct Slot { uint8_t* data; uint64_t length,stride; Size size; };
struct Scratch { uint32_t* raw; uint32_t* a; uint32_t* b; uint32_t* line; gopscale::Axis* map;
                 uint32_t sourceCapacity,destinationCapacity; };
enum class Result { Shown, Pending, Stale, Unsupported, NoSpace };
enum class Commit { Shown, LatchUnknown, Busy, Stale };
// Avoid a request-sized allocation; caller's source, private slot and scratch
// must be live, disjoint ranges for the entire call. No mappings or MMIO here.
template<class Owner> Result present(Owner& owner,Ticket t,const Inputs& in,Size dst,
                                     Scratch sc,const gopcompose::Tables& tables){
  const Size src=in.size;
  if(!t.generation || !t.physical || !t.frame || !owner.current(t))return Result::Stale;
  if(!in.data || in.format!=Format::LinearBGRA8 || !src.w || !src.h ||
     src.w>6400 || src.h>3600 || !erhaidpext::fits(dst.w,dst.h) ||
     src.w>2u*dst.w || src.h>2u*dst.h || dst.w>4u*src.w || dst.h>4u*src.h ||
     in.stride<uint64_t(src.w)*4 || in.stride>UINT32_MAX ||
     (uint64_t(src.h)-1)*in.stride+uint64_t(src.w)*4>in.length)return Result::Unsupported;
  if(!sc.raw || !sc.a || !sc.b || !sc.line || !sc.map ||
     sc.sourceCapacity<src.w || sc.destinationCapacity<dst.w)return Result::NoSpace;
  Slot slot{};
  if(!owner.reserve(t,dst,slot))return Result::Pending;
  const auto pitch=erhaidpext::scanoutPitch(dst.w,dst.h);
  if(!slot.data || slot.size!=dst || slot.stride!=pitch || slot.length<uint64_t(pitch)*dst.h){
    owner.discard(t);return Result::NoSpace;
  }
  gopcompose::RowSource rows{in.data,in.stride,src.w,src.h,gopcompose::kFormatBGRA};
  const auto g=gopscale::resolve({},src.w,src.h,dst.w,dst.h);
  for(uint32_t x=0;x<dst.w;++x)sc.map[x]=gopscale::axis(x,0,dst.w,0,src.w);
  gopscale::Rows cache{sc.a,sc.b};
  // Target remains unmodified until the owner accepts this completely drawn
  // frame. Disconnect before the last row or during commit must drop the slot.
  for(uint32_t y=0;y<dst.h;++y){
    if(!owner.current(t)){owner.discard(t);return Result::Stale;}
    gopscale::row(sc.line,sc.raw,int32_t(y),0,dst.w,rows,g,sc.map,cache,tables);
    if(!y700copy::writeRow(slot.data,pitch,dst.w,dst.h,g.destination,y,
                           reinterpret_cast<const uint8_t*>(sc.line))){
      owner.discard(t);return Result::Unsupported;
    }
  }
  // Commit always consumes the reservation; an uncertain latch is owned by the
  // presenter until retirement. Never free or redraw it on a timeout.
  switch(owner.commit(t)){
    case Commit::Shown:return Result::Shown;
    case Commit::Stale:return Result::Stale;
    default:return Result::Pending;
  }
}
}
// XNU/IOKit-free seam used to exercise the same FC trained menu as the GOP.
// Compile with the staged DpExt.h and FramePlan.h from run.py (these are the
// same FC structs, NOT a separately invented EDID/format model).
#include "FramePlan.h"
namespace fc120dp {
template<class Owner> Result presentLogical(Owner& o,const erhaidpext::Catalog& c,uint32_t native,
        uint32_t logical,Ticket t,Inputs in,Scratch sc,const gopcompose::Tables& tables){
  // Only the transaction owner may attest its FC8 path. Neither catalog width
  // nor an upstream successful GPU allocation is evidence of such a path.
  if(!o.fc8Ready())return Result::Unsupported;
  auto plan=y700v120::select(c,t.generation,logical,native,true);
  if(!plan.physical || t.physical!=c.activeId || t.physical!=plan.physical->id)return Result::Stale;
  auto limit=y700v120::sourceLimit(c,t.generation,native,true);
  if(in.size.w>limit.w+uint32_t(plan.scaled) || in.size.h>limit.h)return Result::Unsupported;
  if(plan.scaled && (in.size.h!=plan.desktop.h ||
     (in.size.w!=plan.desktop.w && in.size.w!=plan.desktop.w+1)))return Result::Unsupported;
  return present(o,t,in,{plan.physical->width,plan.physical->height},sc,tables);
}
}
namespace fc120dp {
enum class Choice { AlreadyPhysical, PhysicalQueued, Refused, Stale };
// A doubled timing ID belongs to WindowServer, never to the DP training ABI.
// Queueing is NOT a successful modeset: re-read the catalog and wait for the
// real active physical ID before rendering. If the caller's generation changed,
// do not silently restore a different sink's logical desktop.
template<class Owner> Choice choose(Owner& owner,const erhaidpext::Catalog& c,
                                    uint32_t generation,uint32_t native,uint32_t logical) {
  if(!generation || generation!=c.generation || !owner.connection(generation))return Choice::Stale;
  auto selected=y700v120::select(c,generation,logical,native,owner.fc8Ready());
  if(!selected.physical)return Choice::Refused;
  const auto id=selected.physical->id;
  if(id==c.activeId)return owner.active(generation,id)?Choice::AlreadyPhysical:Choice::Stale;
  return owner.queuePhysical(generation,id)?Choice::PhysicalQueued:Choice::Stale;
}
}
