// SPDX-License-Identifier: LicenseRef-MITNC-1.0
// This runs alongside the real VT host message dispatcher (test native transport only).
static int testFcEncodeOrientation()
{
  using namespace sm8750video;
  struct Size { uint32_t w, h; bool admitted; };
  const Size cases[] = {
    {320, 240, true}, {1080, 2400, true}, {2400, 1080, true},
    {1904, 3040, true}, {3040, 1904, true},
    {2160, 3840, true}, {3840, 2160, true}, {2160, 4096, true}, {4096, 2160, true},
    {2162, 4096, false}, {4096, 2162, false}, {2176, 2176, false},
    {2160, 4098, false}, {4098, 2160, false}, {1903, 3040, false},
    {3040, 1903, false}, {126, 128, false}, {128, 126, false}
  };
  unsigned geometry = 0, surfaces = 0, sessions = 0, planes = 0, layouts = 0, fails = 0;
  unsigned badGeometry = 0, badSurface = 0, badSession = 0;
  for (const auto &c : cases) for (unsigned mode = 0; mode != 3; ++mode) {
    const bool hevc = mode != 0, ten = mode == 2;
    session::EncGeometry g;
    const bool configured = g.configure(c.w, c.h, false, false, hevc, ten ? 10 : 8);
    ++geometry; if (configured != c.admitted) ++badGeometry;

    host_stub::reset(false, false, false, ten);
    Transport t;
    t.cb = HostCallbacks{&t, Transport::sendCb, host_stub::kClientTask, 1234};
    size_t cursor = 0;
    uint8_t msg[256], uuid[16] = {1}, dim[8];
    { Writer w(msg, sizeof msg); Plist p;
      w.header(cc("+enc"), FlagRequest, uuid, 1);
      w.plist(cc(",cid"), p, p.string(hevc ? kHevcEncoderId : kAvcEncoderId));
      assert(sm8750_video_vtenc_message(&t.sessionSlot, &t.cb, msg, w.size(), nullptr, 0) == 0); }
    if (ten) {
      Writer w(msg, sizeof msg); Plist key, val; w.header(cc("eset"), FlagRequest, uuid, 2);
      w.plist(cc(",key"), key, key.string("ProfileLevel"));
      w.plist(cc(",val"), val, val.string("HEVC_Main10_AutoLevel"));
      assert(sm8750_video_vtenc_message(&t.sessionSlot,&t.cb,msg,w.size(),nullptr,0)==0);
      const auto &reply=t.msgs.back().bytes; int32_t e=-1;
      assert(paramS32(reply.data(), uint32_t(reply.size()), cc(",err"), e) && e==0);
    }
    { Writer w(msg, sizeof msg); w.header(cc("esta"), FlagRequest, uuid, 3);
      put32(dim, c.w); put32(dim + 4, c.h); w.raw(cc(",vdi"), cc("=wxh"), dim, 8);
      assert(sm8750_video_vtenc_message(&t.sessionSlot, &t.cb, msg, w.size(), nullptr, 0) == 0); }
    t.pumpGuestReplies(cursor);
    ++sessions;
    if (!(c.admitted ? (t.gotEstaOk && t.epbaReplies == 1) :
                       (!t.gotEstaOk && t.epbaReplies == 0 && t.lastErr == -12910))) ++badSession;
    // Check the width and height that VT receives, not just the successful
    // request. Only compare when the real host accepted the request.
    if(t.gotEstaOk) {
      unsigned replies=0;
      for(const auto &r:t.msgs) {
        Header h;
        assert(header(r.bytes.data(),uint32_t(r.bytes.size()),h));
        if(h.type!=cc("Epba")) continue;
        ++replies; Param a; PlistView pv; int64_t returnedW=-1,returnedH=-1;
        assert(param(r.bytes.data(),uint32_t(r.bytes.size()),cc(",pba"),a) && pv.parse(a.value,a.size));
        assert(pv.forEachDict(pv.topObject,[&](const char *k,uint64_t vr) {
          if(!std::strcmp(k,"Width")) return pv.asInt(vr,returnedW);
          if(!std::strcmp(k,"Height")) return pv.asInt(vr,returnedH);
          return true;
        }));
        if(returnedW!=c.w || returnedH!=c.h) ++fails;
      }
      if(replies!=1) ++fails;
    }
    sm8750_video_vtenc_destroy(&t.sessionSlot); assert(!t.sessionSlot);

    // Padded rows and different horizontal/vertical patterns: a transpose or
    // an accidental scanline/stride swap is not a successful portrait copy.
    const unsigned bpp = ten ? 2u : 1u, pitch = (c.w*bpp + 63u)/64u*64u + 32u;
    for (bool full : {false,true}) {
      vtcontract::Surface s{};
      s.id=19; s.format=ten ? (full?cc("xf20"):cc("x420")) : (full?cc("420f"):cc("420v")); s.planes=2;
      s.plane[0]={c.w,c.h,128,pitch,0};
      s.plane[1]={c.w/2,c.h/2,128+uint64_t(pitch)*c.h+128,pitch,0};
      s.size=s.plane[1].offset+uint64_t(pitch)*(c.h/2);
      const bool allowed=validEncodeSurface(s,c.w,c.h,ten?10:8);
      ++surfaces; if(allowed!=c.admitted) ++badSurface;
      if (!allowed || !configured || !c.admitted || (c.w!=1904 && c.w!=3040)) continue;
      std::vector<uint8_t> src(s.size, 0xab), raw(g.raw, 0xcd), expected(g.raw, 0xcd);
      for (unsigned plane=0;plane<2;++plane) {
        const unsigned rows=plane?c.h/2:c.h;
        for (unsigned y=0;y<rows;++y) for (unsigned x=0;x<c.w;++x) {
          const unsigned v=(11*x+23*y+37*plane+3*full)&(ten?1023u:255u);
          const uint16_t val=uint16_t(ten?v<<6:v);
          const auto srcAt=s.plane[plane].offset+uint64_t(y)*pitch+x*bpp;
          const auto dstAt=(plane?g.uvOffset:0u)+uint64_t(y)*g.stride+x*bpp;
          src[srcAt]=expected[dstAt]=uint8_t(val);
          if(ten) src[srcAt+1]=expected[dstAt+1]=uint8_t(val>>8);
        }
      }
      ++planes;
      if(!copySurfaceToRaw(s,src.data(),g,raw.data(),g.raw)||raw!=expected) ++fails;
    }
    if(configured && c.admitted) {
      // Calculate the FC NV12/P010 layout from independent row/plane rules.
      const uint64_t align = ten?256:128;
      const uint64_t stride=(uint64_t(c.w)*bpp+align-1)/align*align;
      const uint64_t scan=(uint64_t(c.h)+31)/32*32;
      const uint64_t uvScan=(uint64_t(c.h/2)+15)/16*16;
      const uint64_t raw=((scan+uvScan)*stride+4095)/4096*4096;
      if(g.stride!=stride || g.scanlines!=scan || g.uvOffset!=stride*scan || g.raw!=raw ||
         g.inputSlots!=((ten && uint64_t(c.w)*c.h>1920u*1080u)?2u:4u)) ++fails;
      session::Layout layout;
      if(!session::populateEncLayout(layout,g) || layout.arenaBytes()>session::kAvcArenaBytes ||
         !layout.arenaBytes() || g.width!=c.w || g.height!=c.h) ++fails;
      ++layouts;
      if(c.w==1904 && c.h==3040)
        std::printf("FC portrait mode=%u %ux%u stride=%u scan=%u uv=%u raw=%u arena=%u\n",
                    mode,c.w,c.h,g.stride,g.scanlines,g.uvOffset,g.raw,layout.arenaBytes());
    }
  }
  // A valid active rectangle does not admit a mode whose buffers exceed the
  // board's 256 MiB session budget: keep this independent of orientation.
  for(const auto &c : {Size{2160,3840,true},Size{3840,2160,true}}) {
    session::EncGeometry g;
    if(g.configure(c.w,c.h,false,true)) {
      session::Layout l; if(session::populateEncLayout(l,g)) ++fails;
    } else if(c.w==3840) ++fails;
  }
  const unsigned initial = badGeometry+badSurface+badSession;
  std::printf("FC portrait: geometry=%u surface=%u protocol=%u actual_copies=%u layouts=%u "
              "geometry_miss=%u surface_miss=%u protocol_miss=%u other_miss=%u\n",
              geometry,surfaces,sessions,planes,layouts,badGeometry,badSurface,badSession,fails);
  return initial || fails ? 1 : 0;
}
