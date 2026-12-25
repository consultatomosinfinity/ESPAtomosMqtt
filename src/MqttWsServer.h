#pragma once
#include <Arduino.h>
#include <WiFi.h>
#include "MqttRouter.h"

namespace ESPAtomosMqtt {

class MqttWsServer {
public:
  static const uint8_t MAX_WS_CLIENTS = 4;

  explicit MqttWsServer(MqttRouter &router, uint16_t port = 9001);
  explicit MqttWsServer(uint16_t port = 9001); // usa defaultMqttRouter()
  void begin();
  void loop();
  bool hasClient(); // intencionalmente sem const: compatibilidade validada no core 3.3.12
  uint8_t activeConnections();

private:
  struct Session : public PacketSink {
    MqttWsServer *owner;
    uint8_t index;
    WiFiClient client;
    int8_t routerSlot;
    bool sendMqttPacket(const uint8_t *packet, size_t length) override;
    void closeTransport() override;
  };

  void acceptOne();
  void cleanupSessions();
  bool acceptAndHandshake(WiFiClient &client);
  bool readFrame(uint8_t index);
  bool readExact(Session &session, uint8_t *dst, size_t length);
  bool writeAll(WiFiClient &client, const uint8_t *src, size_t length);
  bool sendWsFrame(uint8_t index, uint8_t opcode, const uint8_t *payload, size_t length);
  void dropSession(uint8_t index);

  MqttRouter *router_;
  WiFiServer server_;
  Session sessions_[MAX_WS_CLIENTS];
};

} // namespace ESPAtomosMqtt
