#include "MqttWsServer.h"
#include <string.h>
#include <strings.h>
#include <mbedtls/base64.h>
#include <mbedtls/sha1.h>

namespace ESPAtomosMqtt {
namespace {
const char kGuid[] = "258EAFA5-E914-47DA-95CA-C5AB0DC85B11";
const size_t kHeaderCapacity = 2048;
const size_t kWsPayloadMax = MqttRouter::MAX_PACKET_SIZE;

bool headerValue(const char *headers, const char *wanted, char *out, size_t outSize) {
  const char *line = strstr(headers, "\r\n");
  if (!line) return false;
  line += 2;
  while (*line) {
    const char *end = strstr(line, "\r\n");
    if (!end || end == line) break;
    const char *colon = static_cast<const char *>(memchr(line, ':', end - line));
    if (colon && static_cast<size_t>(colon - line) == strlen(wanted) &&
        strncasecmp(line, wanted, strlen(wanted)) == 0) {
      const char *value = colon + 1;
      while (value < end && (*value == ' ' || *value == '\t')) ++value;
      size_t n = static_cast<size_t>(end - value);
      while (n && (value[n - 1] == ' ' || value[n - 1] == '\t')) --n;
      if (!outSize || n >= outSize) return false;
      memcpy(out, value, n);
      out[n] = '\0';
      return true;
    }
    line = end + 2;
  }
  return false;
}

bool offersMqtt(const char *protocols) {
  char copy[128];
  strncpy(copy, protocols, sizeof(copy) - 1);
  copy[sizeof(copy) - 1] = '\0';
  char *save = 0;
  for (char *token = strtok_r(copy, ", \t", &save); token;
       token = strtok_r(0, ", \t", &save)) {
    if (strcmp(token, "mqtt") == 0) return true;
  }
  return false;
}
} // namespace

bool MqttWsServer::Session::sendMqttPacket(const uint8_t *packet, size_t length) {
  return owner && owner->sendWsFrame(index, 0x2, packet, length);
}

void MqttWsServer::Session::closeTransport() {
  client.stop();
}

MqttWsServer::MqttWsServer(MqttRouter &router, uint16_t port)
    : router_(&router), server_(port, MAX_WS_CLIENTS) {
  for (uint8_t i = 0; i < MAX_WS_CLIENTS; ++i) {
    sessions_[i].owner = this;
    sessions_[i].index = i;
    sessions_[i].routerSlot = -1;
  }
}

MqttWsServer::MqttWsServer(uint16_t port)
    : MqttWsServer(defaultMqttRouter(), port) {}

void MqttWsServer::begin() {
  server_.begin();
  server_.setNoDelay(true);
}

void MqttWsServer::loop() {
  cleanupSessions();
  acceptOne();
  for (uint8_t i = 0; i < MAX_WS_CLIENTS; ++i) {
    Session &s = sessions_[i];
    if (s.client && s.client.connected() && s.client.available() > 0) {
      if (!readFrame(i)) dropSession(i);
    }
  }
}

bool MqttWsServer::hasClient() {
  return activeConnections() != 0;
}

uint8_t MqttWsServer::activeConnections() {
  uint8_t count = 0;
  for (uint8_t i = 0; i < MAX_WS_CLIENTS; ++i)
    if (sessions_[i].client && sessions_[i].client.connected()) ++count;
  return count;
}

void MqttWsServer::cleanupSessions() {
  for (uint8_t i = 0; i < MAX_WS_CLIENTS; ++i) {
    Session &s = sessions_[i];
    if (s.routerSlot >= 0 && (!s.client || !s.client.connected())) dropSession(i);
  }
}

void MqttWsServer::acceptOne() {
  int freeIndex = -1;
  for (uint8_t i = 0; i < MAX_WS_CLIENTS; ++i) {
    if (!sessions_[i].client || !sessions_[i].client.connected()) {
      freeIndex = i;
      break;
    }
  }
  if (freeIndex < 0) return;

  WiFiClient incoming = server_.accept();
  if (!incoming) return;
  incoming.setNoDelay(true); // preserve tested Arduino-ESP32 3.3.12 behavior
  incoming.setTimeout(1200);
  if (!acceptAndHandshake(incoming)) {
    incoming.stop();
    return;
  }

  Session &s = sessions_[freeIndex];
  s.client = incoming;
  s.client.setNoDelay(true);
  s.client.setTimeout(150);
  s.routerSlot = router_->attach(&s);
  if (s.routerSlot < 0) dropSession(freeIndex);
}

bool MqttWsServer::acceptAndHandshake(WiFiClient &client) {
  // Chrome can send headers exceeding 900 bytes; keep the validated 2048-byte
  // capacity (including the terminating NUL) from the hardware-tested PoC.
  char request[kHeaderCapacity];
  size_t used = 0;
  const uint32_t started = millis();
  while (used < sizeof(request) - 1 && millis() - started < 1200) {
    while (client.available() && used < sizeof(request) - 1) {
      const int ch = client.read();
      if (ch < 0) break;
      request[used++] = static_cast<char>(ch);
      request[used] = '\0';
      if (used >= 4 && memcmp(request + used - 4, "\r\n\r\n", 4) == 0)
        goto headers_complete;
    }
    delay(1);
  }
  return false;

headers_complete:
  request[used] = '\0';
  if (strncmp(request, "GET /mqtt HTTP/1.", 17) != 0) return false;

  char key[128] = {0};
  char protocol[128] = {0};
  if (!headerValue(request, "Sec-WebSocket-Key", key, sizeof(key)) ||
      !headerValue(request, "Sec-WebSocket-Protocol", protocol, sizeof(protocol)) ||
      !offersMqtt(protocol)) return false;

  char hashInput[128];
  const int inputLen = snprintf(hashInput, sizeof(hashInput), "%s%s", key, kGuid);
  if (inputLen <= 0 || static_cast<size_t>(inputLen) >= sizeof(hashInput)) return false;
  unsigned char digest[20];
  // Arduino-ESP32 3.3.12 / mbedTLS 3.x exports mbedtls_sha1 (no _ret suffix).
  if (mbedtls_sha1(reinterpret_cast<const unsigned char *>(hashInput),
                   static_cast<size_t>(inputLen), digest) != 0) return false;
  unsigned char accept[40];
  size_t acceptLen = 0;
  if (mbedtls_base64_encode(accept, sizeof(accept) - 1, &acceptLen,
                            digest, sizeof(digest)) != 0 || acceptLen >= sizeof(accept))
    return false;
  accept[acceptLen] = '\0';

  char response[320];
  const int responseLen = snprintf(response, sizeof(response),
      "HTTP/1.1 101 Switching Protocols\r\n"
      "Upgrade: websocket\r\n"
      "Connection: Upgrade\r\n"
      "Sec-WebSocket-Accept: %s\r\n"
      "Sec-WebSocket-Protocol: mqtt\r\n\r\n", accept);
  return responseLen > 0 && static_cast<size_t>(responseLen) < sizeof(response) &&
         writeAll(client, reinterpret_cast<const uint8_t *>(response), responseLen);
}

bool MqttWsServer::readExact(Session &session, uint8_t *dst, size_t length) {
  size_t done = 0;
  const uint32_t started = millis();
  while (done < length && session.client.connected() && millis() - started < 500) {
    const int n = session.client.read(dst + done, length - done);
    if (n > 0) done += static_cast<size_t>(n);
    else delay(1);
  }
  return done == length;
}

bool MqttWsServer::readFrame(uint8_t index) {
  Session &s = sessions_[index];
  uint8_t h[2];
  if (!readExact(s, h, sizeof(h))) return false;
  const bool fin = (h[0] & 0x80) != 0;
  const uint8_t opcode = h[0] & 0x0f;
  if (!fin || (h[0] & 0x70) != 0 || (h[1] & 0x80) == 0) return false;
  uint64_t length = h[1] & 0x7f;
  if (length == 126) {
    uint8_t ext[2];
    if (!readExact(s, ext, 2)) return false;
    length = (static_cast<uint16_t>(ext[0]) << 8) | ext[1];
  } else if (length == 127) {
    uint8_t ext[8];
    if (!readExact(s, ext, 8) || (ext[0] & 0x80)) return false;
    length = 0;
    for (size_t i = 0; i < 8; ++i) length = (length << 8) | ext[i];
  }
  if (length > kWsPayloadMax) return false;
  uint8_t mask[4];
  if (!readExact(s, mask, sizeof(mask))) return false;
  uint8_t payload[kWsPayloadMax];
  if (length && !readExact(s, payload, static_cast<size_t>(length))) return false;
  for (size_t i = 0; i < length; ++i) payload[i] ^= mask[i & 3];

  if (opcode == 0x8) return false;
  if (opcode == 0x9) return sendWsFrame(index, 0xA, payload, static_cast<size_t>(length));
  if (opcode != 0x2 || s.routerSlot < 0) return false;
  return router_->feed(static_cast<uint8_t>(s.routerSlot), payload, static_cast<size_t>(length));
}

bool MqttWsServer::writeAll(WiFiClient &client, const uint8_t *src, size_t length) {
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

bool MqttWsServer::sendWsFrame(uint8_t index, uint8_t opcode,
                               const uint8_t *payload, size_t length) {
  if (index >= MAX_WS_CLIENTS) return false;
  WiFiClient &client = sessions_[index].client;
  if (!client || !client.connected()) return false;
  uint8_t header[10];
  size_t hlen = 0;
  header[hlen++] = static_cast<uint8_t>(0x80 | (opcode & 0x0f));
  if (length < 126) {
    header[hlen++] = static_cast<uint8_t>(length);
  } else if (length <= 0xffff) {
    header[hlen++] = 126;
    header[hlen++] = static_cast<uint8_t>(length >> 8);
    header[hlen++] = static_cast<uint8_t>(length);
  } else {
    header[hlen++] = 127;
    for (int shift = 56; shift >= 0; shift -= 8)
      header[hlen++] = static_cast<uint8_t>(static_cast<uint64_t>(length) >> shift);
  }
  return writeAll(client, header, hlen) && (!length || writeAll(client, payload, length));
}

void MqttWsServer::dropSession(uint8_t index) {
  if (index >= MAX_WS_CLIENTS) return;
  Session &s = sessions_[index];
  if (s.routerSlot >= 0) {
    router_->detach(static_cast<uint8_t>(s.routerSlot));
    s.routerSlot = -1;
  }
  s.client.stop();
}

} // namespace ESPAtomosMqtt
