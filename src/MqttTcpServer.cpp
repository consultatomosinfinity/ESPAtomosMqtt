#include "MqttTcpServer.h"

namespace ESPAtomosMqtt {

bool MqttTcpServer::Session::sendMqttPacket(const uint8_t *packet, size_t length) {
  return owner && owner->writeAll(client, packet, length);
}

void MqttTcpServer::Session::closeTransport() {
  client.stop();
}

MqttTcpServer::MqttTcpServer(MqttRouter &router, uint16_t port)
    : router_(&router), server_(port, MAX_TCP_CLIENTS) {
  for (uint8_t i = 0; i < MAX_TCP_CLIENTS; ++i) {
    sessions_[i].owner = this;
    sessions_[i].index = i;
    sessions_[i].routerSlot = -1;
  }
}

MqttTcpServer::MqttTcpServer(uint16_t port)
    : MqttTcpServer(defaultMqttRouter(), port) {}

void MqttTcpServer::begin() {
  server_.begin();
  server_.setNoDelay(true);
}

void MqttTcpServer::loop() {
  cleanupSessions();
  acceptOne();
  uint8_t buffer[128];
  for (uint8_t i = 0; i < MAX_TCP_CLIENTS; ++i) {
    Session &s = sessions_[i];
    if (!s.client || !s.client.connected() || s.routerSlot < 0) continue;
    const int available = s.client.available();
    if (available <= 0) continue;
    const size_t request = available > static_cast<int>(sizeof(buffer))
                             ? sizeof(buffer) : static_cast<size_t>(available);
    const int received = s.client.read(buffer, request);
    if (received <= 0 ||
        !router_->feed(static_cast<uint8_t>(s.routerSlot), buffer,
                       static_cast<size_t>(received))) dropSession(i);
  }
}

uint8_t MqttTcpServer::activeConnections() {
  uint8_t count = 0;
  for (uint8_t i = 0; i < MAX_TCP_CLIENTS; ++i)
    if (sessions_[i].client && sessions_[i].client.connected()) ++count;
  return count;
}

bool MqttTcpServer::hasClient() {
  return activeConnections() != 0;
}

void MqttTcpServer::cleanupSessions() {
  for (uint8_t i = 0; i < MAX_TCP_CLIENTS; ++i) {
    Session &s = sessions_[i];
    if (s.routerSlot >= 0 && (!s.client || !s.client.connected())) dropSession(i);
  }
}

void MqttTcpServer::acceptOne() {
  int freeIndex = -1;
  for (uint8_t i = 0; i < MAX_TCP_CLIENTS; ++i) {
    if (!sessions_[i].client || !sessions_[i].client.connected()) {
      freeIndex = i;
      break;
    }
  }
  if (freeIndex < 0) return;
  WiFiClient incoming = server_.accept();
  if (!incoming) return;
  incoming.setNoDelay(true);
  incoming.setTimeout(150);
  Session &s = sessions_[freeIndex];
  s.client = incoming;
  s.routerSlot = router_->attach(&s);
  if (s.routerSlot < 0) dropSession(freeIndex);
}

bool MqttTcpServer::writeAll(WiFiClient &client, const uint8_t *src, size_t length) {
  size_t done = 0;
  const uint32_t started = millis();
  while (done < length && millis() - started < 1500) {
    const size_t n = client.write(src + done, length - done);
    if (n > 0) done += n;
    else {
      if (!client.connected()) return false;
      delay(1);
    }
  }
  return done == length;
}

void MqttTcpServer::dropSession(uint8_t index) {
  if (index >= MAX_TCP_CLIENTS) return;
  Session &s = sessions_[index];
  if (s.routerSlot >= 0) {
    router_->detach(static_cast<uint8_t>(s.routerSlot));
    s.routerSlot = -1;
  }
  s.client.stop();
}

} // namespace ESPAtomosMqtt
