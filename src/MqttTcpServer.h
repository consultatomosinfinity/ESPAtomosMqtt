#pragma once
#include <Arduino.h>
#include <WiFi.h>
#include "MqttRouter.h"

namespace ESPAtomosMqtt {

class MqttTcpServer {
public:
  static const uint8_t MAX_TCP_CLIENTS = MqttRouter::MAX_CLIENTS;

  explicit MqttTcpServer(MqttRouter &router, uint16_t port = 1883);
  explicit MqttTcpServer(uint16_t port = 1883); // usa defaultMqttRouter()
  void begin();
  void loop();
  bool hasClient();
  uint8_t activeConnections();

private:
  struct Session : public PacketSink {
    MqttTcpServer *owner;
    uint8_t index;
    WiFiClient client;
    int8_t routerSlot;
    bool sendMqttPacket(const uint8_t *packet, size_t length) override;
    void closeTransport() override;
  };

  void acceptOne();
  void cleanupSessions();
  bool writeAll(WiFiClient &client, const uint8_t *src, size_t length);
  void dropSession(uint8_t index);

  MqttRouter *router_;
  WiFiServer server_;
  Session sessions_[MAX_TCP_CLIENTS];
};

} // namespace ESPAtomosMqtt
