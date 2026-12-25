#include "MqttMiniCore.h"
#include <assert.h>
#include <stdio.h>
#include <vector>

using namespace ESPAtomosMqtt;

class Capture : public PacketSink {
public:
  std::vector<uint8_t> last;
  bool sendMqttPacket(const uint8_t *p, size_t n) override {
    last.assign(p, p + n);
    return true;
  }
};

int main() {
  MqttMiniCore core;
  Capture capture;
  core.setSink(&capture);
  const uint8_t connect[] = {
    0x10, 0x0e, 0x00, 0x04, 'M', 'Q', 'T', 'T', 0x04, 0x02,
    0x00, 0x3c, 0x00, 0x02, 'i', 'd'
  };
  assert(core.feed(connect, sizeof(connect)));
  const uint8_t expectedConnack[] = {0x20, 0x02, 0x00, 0x00};
  assert(capture.last.size() == sizeof(expectedConnack));
  for (size_t i = 0; i < sizeof(expectedConnack); ++i)
    assert(capture.last[i] == expectedConnack[i]);
  assert(core.connected());

  const uint8_t pingreq[] = {0xc0, 0x00};
  assert(core.feed(pingreq, sizeof(pingreq)));
  const uint8_t expectedPingresp[] = {0xd0, 0x00};
  assert(capture.last.size() == sizeof(expectedPingresp));
  for (size_t i = 0; i < sizeof(expectedPingresp); ++i)
    assert(capture.last[i] == expectedPingresp[i]);

  MqttMiniCore fragmented;
  Capture fragmentedCapture;
  fragmented.setSink(&fragmentedCapture);
  assert(fragmented.feed(connect, 5));
  assert(fragmentedCapture.last.empty());
  assert(fragmented.feed(connect + 5, sizeof(connect) - 5));
  assert(fragmentedCapture.last.size() == sizeof(expectedConnack));
  for (size_t i = 0; i < sizeof(expectedConnack); ++i)
    assert(fragmentedCapture.last[i] == expectedConnack[i]);

  MqttMiniCore invalid;
  Capture invalidCapture;
  invalid.setSink(&invalidCapture);
  uint8_t wrongLevel[sizeof(connect)];
  for (size_t i = 0; i < sizeof(connect); ++i) wrongLevel[i] = connect[i];
  wrongLevel[8] = 3;
  assert(!invalid.feed(wrongLevel, sizeof(wrongLevel)));
  assert(invalidCapture.last.empty());

  puts("PASS: CONNECT -> 20 02 00 00; PINGREQ -> D0 00");
  return 0;
}
