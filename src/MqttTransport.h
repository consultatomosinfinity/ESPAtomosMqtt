#pragma once
#include <stddef.h>
#include <stdint.h>

namespace ESPAtomosMqtt {

// Implementado por cada sessão TCP ou WebSocket. O roteador só conhece este
// contrato; não abre sockets nem sabe como o pacote MQTT será transportado.
class PacketSink {
public:
  virtual ~PacketSink() {}
  virtual bool sendMqttPacket(const uint8_t *packet, size_t length) = 0;
  virtual void closeTransport() {}
};

} // namespace ESPAtomosMqtt
