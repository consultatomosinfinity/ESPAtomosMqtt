#pragma once
#include <stddef.h>
#include <stdint.h>
#include "MqttTransport.h"

namespace ESPAtomosMqtt {

// Núcleo MQTT mínimo da PoC da Fase 1, mantido para compatibilidade e testes.
// Na Fase 2, os listeners usam MqttRouter para compartilhar estado entre todos
// os clientes TCP e WebSocket.
class MqttMiniCore {
public:
  static const size_t kBufferSize = 512;

  MqttMiniCore();
  void setSink(PacketSink *sink);
  bool feed(const uint8_t *bytes, size_t length);
  bool connected() const { return connected_; }
  void reset();

private:
  bool push(uint8_t byte);
  uint8_t peek(size_t offset) const;
  uint8_t pop();
  bool processPackets();
  bool processConnect(const uint8_t *packet, size_t length);
  bool send(const uint8_t *packet, size_t length);

  uint8_t ring_[kBufferSize];
  size_t head_;
  size_t count_;
  PacketSink *sink_;
  bool connected_;
};

} // namespace ESPAtomosMqtt
