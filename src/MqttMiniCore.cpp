#include "MqttMiniCore.h"
#include <string.h>

namespace ESPAtomosMqtt {
namespace {
const uint8_t kConnack[] = {0x20, 0x02, 0x00, 0x00};
const uint8_t kPingresp[] = {0xD0, 0x00};

bool readLengthPrefixed(const uint8_t *p, size_t end, size_t &pos,
                        bool binaryField = false) {
  (void)binaryField;
  if (pos + 2 > end) return false;
  const size_t n = (static_cast<size_t>(p[pos]) << 8) | p[pos + 1];
  pos += 2;
  if (n > end - pos) return false;
  pos += n;
  return true;
}

bool validConnect(const uint8_t *packet, size_t total) {
  if (total < 2 || packet[0] != 0x10) return false; // CONNECT, flags 0000

  size_t remaining = 0;
  size_t multiplier = 1;
  size_t pos = 1;
  uint8_t digit = 0;
  unsigned count = 0;
  do {
    if (pos >= total || count == 4) return false;
    digit = packet[pos++];
    remaining += static_cast<size_t>(digit & 0x7f) * multiplier;
    multiplier *= 128;
    ++count;
  } while ((digit & 0x80) != 0);
  if (pos + remaining != total) return false;
  const size_t end = total;

  // Variable header: Protocol Name, Level, Flags, Keep Alive.
  if (pos + 2 > end) return false;
  const size_t protoLen = (static_cast<size_t>(packet[pos]) << 8) | packet[pos + 1];
  pos += 2;
  if (protoLen != 4 || pos + protoLen + 4 > end ||
      memcmp(packet + pos, "MQTT", 4) != 0) return false;
  pos += protoLen;
  if (packet[pos++] != 4) return false; // MQTT 3.1.1 / MQTT.js protocolVersion: 4
  const uint8_t flags = packet[pos++];
  if ((flags & 0x01) != 0) return false; // reserved bit
  if ((flags & 0x40) != 0 && (flags & 0x80) == 0) return false;
  const bool willFlag = (flags & 0x04) != 0;
  const uint8_t willQos = (flags >> 3) & 0x03;
  if (willQos == 3 || (!willFlag && (flags & 0x38) != 0)) return false;
  if (pos + 2 > end) return false; // Keep Alive
  pos += 2;

  // Payload: Client Identifier is mandatory and first. Empty ID is only
  // accepted with Clean Session; a production broker must assign a unique ID.
  if (pos + 2 > end) return false;
  const size_t clientIdLen = (static_cast<size_t>(packet[pos]) << 8) | packet[pos + 1];
  pos += 2;
  if (clientIdLen > end - pos) return false;
  if (clientIdLen == 0 && (flags & 0x02) == 0) return false;
  pos += clientIdLen;

  if (willFlag) {
    if (!readLengthPrefixed(packet, end, pos) ||
        !readLengthPrefixed(packet, end, pos, true)) return false;
  }
  if ((flags & 0x80) != 0 && !readLengthPrefixed(packet, end, pos)) return false;
  if ((flags & 0x40) != 0 && !readLengthPrefixed(packet, end, pos, true)) return false;
  return pos == end;
}
} // namespace

MqttMiniCore::MqttMiniCore() : head_(0), count_(0), sink_(0), connected_(false) {}

void MqttMiniCore::setSink(PacketSink *sink) { sink_ = sink; }

void MqttMiniCore::reset() {
  head_ = 0;
  count_ = 0;
  connected_ = false;
}

bool MqttMiniCore::push(uint8_t byte) {
  if (count_ == kBufferSize) return false;
  ring_[(head_ + count_) % kBufferSize] = byte;
  ++count_;
  return true;
}

uint8_t MqttMiniCore::peek(size_t offset) const {
  return ring_[(head_ + offset) % kBufferSize];
}

uint8_t MqttMiniCore::pop() {
  const uint8_t value = ring_[head_];
  head_ = (head_ + 1) % kBufferSize;
  --count_;
  return value;
}

bool MqttMiniCore::send(const uint8_t *packet, size_t length) {
  return sink_ && sink_->sendMqttPacket(packet, length);
}

bool MqttMiniCore::feed(const uint8_t *bytes, size_t length) {
  if (!bytes && length) return false;
  for (size_t i = 0; i < length; ++i) {
    if (!push(bytes[i])) return false;
  }
  return processPackets();
}

bool MqttMiniCore::processPackets() {
  while (count_ >= 2) {
    size_t remaining = 0;
    size_t multiplier = 1;
    size_t headerLength = 1;
    uint8_t digit = 0;
    unsigned encodedLengthBytes = 0;
    do {
      if (headerLength >= count_) return true; // packet header is fragmented
      if (encodedLengthBytes == 4) return false;
      digit = peek(headerLength++);
      remaining += static_cast<size_t>(digit & 0x7f) * multiplier;
      multiplier *= 128;
      ++encodedLengthBytes;
    } while ((digit & 0x80) != 0);

    const size_t total = headerLength + remaining;
    if (total > kBufferSize) return false;
    if (count_ < total) return true; // packet body is fragmented

    uint8_t packet[kBufferSize];
    for (size_t i = 0; i < total; ++i) packet[i] = pop();
    const uint8_t type = packet[0] >> 4;
    const uint8_t flags = packet[0] & 0x0f;
    if (type == 1) {
      if (!validConnect(packet, total)) return false;
      connected_ = true;
      if (!send(kConnack, sizeof(kConnack))) return false;
    } else if (type == 12 && flags == 0 && remaining == 0 && connected_) {
      if (!send(kPingresp, sizeof(kPingresp))) return false;
    }
    // PoC intentionally handles only CONNECT and PINGREQ; the later router
    // layer adds SUBSCRIBE/PUBLISH and their acknowledgements.
  }
  return true;
}

} // namespace ESPAtomosMqtt
