// SPDX-License-Identifier: BSD-2-Clause-Patent
// Injected into the local SleepBoard fixture after controller setup.
// The statistics decoder observes each byte once. The HCI shim advances
// only over bytes the tty accepted, even during a partially delivered frame.
{
  const std::vector<std::vector<uint8_t>> frames = {
    {0x04,0xff,0x04,0xfc,0xfd,0xfe,0x00},
    {0x02,0x01,0x20,0x04,0x00,0xfd,0x04,0xfc,0xfe},
    {0x03,0x01,0x00,0x03,0xff,0xfd,0xfe},
    {0x05,0x02,0x00,0x03,0x00,0xfe,0xfc,0xfd},
  };
  const auto resets = b.chip.resets;
  unsigned cases = 0;
  for (const auto &frame : frames) for (size_t split=1; split<frame.size(); ++split) {
    H4Decoder observer{};
    std::vector<uint8_t> packet, delivered;
    auto observe = [&](uint8_t type, const uint8_t *data, size_t size) {
      CHECK(type==frame[0] && data && size==frame.size()-1);
      packet.push_back(type);
      if (data) packet.insert(packet.end(),data,data+size);
    };
    auto accept = [&](const uint8_t *data, size_t size) {
      delivered.insert(delivered.end(),data,data+size);
      return size;
    };
    observer.feed(frame.data(),split,observe);
    CHECK(packet.empty() && shim.forwardRealRx(frame.data(),split,accept)==split);
    CHECK(shim.rxFramer.pos==split);
    CHECK(uartSuspend(gB,hw)==kBtOk && !gB.uart.clocked);
    CHECK(uartResume(gB,hw,o)==kBtOk && gB.port.baud==3200000);
    const auto *rest=frame.data()+split;
    const size_t left=frame.size()-split;
    observer.feed(rest,left,observe);
    CHECK(shim.forwardRealRx(rest,left,[](const uint8_t *,size_t) -> size_t { return 0; })==0);
    CHECK(shim.rxFramer.pos==split && shim.forwardRealRx(rest,left,accept)==left);
    CHECK(!shim.rxFramer.pos && packet==frame && delivered==frame);
    CHECK(observer.stats().packets==1 && !observer.stats().resyncs && !observer.stats().ibs);
    CHECK(b.chip.resets==resets && !b.unclocked && gB.port.rawHave==0);
    ++cases;
  }
  std::printf("H4 park: %u packet splits with receive backpressure\n",cases);
}
