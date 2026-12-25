#include "MqttRouter.h"
#include <stdio.h>
#include <string.h>

namespace ESPAtomosMqtt {
namespace {

bool decodeRemaining(const uint8_t *packet, size_t total, size_t &headerLength,
                     size_t &remaining) {
  headerLength = 1;
  remaining = 0;
  size_t multiplier = 1;
  uint8_t digit = 0;
  unsigned count = 0;
  do {
    if (headerLength >= total || count == 4) return false;
    digit = packet[headerLength++];
    remaining += static_cast<size_t>(digit & 0x7f) * multiplier;
    multiplier *= 128;
    ++count;
  } while (digit & 0x80);
  return headerLength + remaining == total;
}

bool readU16(const uint8_t *p, size_t end, size_t &pos, uint16_t &value) {
  if (pos + 2 > end) return false;
  value = (static_cast<uint16_t>(p[pos]) << 8) | p[pos + 1];
  pos += 2;
  return true;
}

bool readField(const uint8_t *p, size_t end, size_t &pos,
               const uint8_t **value, size_t &length) {
  uint16_t n = 0;
  if (!readU16(p, end, pos, n) || n > end - pos) return false;
  *value = p + pos;
  length = n;
  pos += n;
  return true;
}

bool validTopic(const char *topic, size_t length) {
  if (!length || length >= MqttRouter::MAX_TOPIC_LENGTH) return false;
  for (size_t i = 0; i < length; ++i) {
    if (topic[i] == '+' || topic[i] == '#' || topic[i] == '\0') return false;
  }
  return true;
}

bool validFilter(const char *filter, size_t length) {
  if (!length || length >= MqttRouter::MAX_TOPIC_LENGTH) return false;
  size_t start = 0;
  while (start < length) {
    if (filter[start] == '\0') return false;
    size_t end = start;
    while (end < length && filter[end] != '/') ++end;
    for (size_t i = start; i < end; ++i) {
      if (filter[i] == '#' && !(i == start && end == start + 1 && end == length))
        return false;
      if (filter[i] == '+' && !(i == start && end == start + 1)) return false;
    }
    if (end == length) break;
    start = end + 1;
    // A trailing slash is an empty final level; it is valid and contains no wildcard.
    if (start == length) break;
  }
  return true;
}

bool topicMatches(const char *filter, const char *topic) {
  if (topic[0] == '$' && filter[0] != '$') return false;
  const size_t filterLength = strlen(filter);
  const size_t topicLength = strlen(topic);
  size_t f = 0;
  size_t t = 0;
  while (true) {
    size_t fe = f;
    size_t te = t;
    while (fe < filterLength && filter[fe] != '/') ++fe;
    while (te < topicLength && topic[te] != '/') ++te;
    const size_t fl = fe - f;
    const size_t tl = te - t;
    if (fl == 1 && filter[f] == '#') return true;
    if (!(fl == 1 && filter[f] == '+') &&
        (fl != tl || memcmp(filter + f, topic + t, fl) != 0)) return false;

    const bool fMore = fe < filterLength;
    const bool tMore = te < topicLength;
    if (!fMore && !tMore) return true;
    if (fMore && !tMore) {
      const size_t next = fe + 1;
      return next + 1 == filterLength && filter[next] == '#';
    }
    if (!fMore || !tMore) return false;
    f = fe + 1;
    t = te + 1;
  }
}

size_t encodeRemaining(size_t value, uint8_t *out) {
  size_t n = 0;
  do {
    uint8_t digit = static_cast<uint8_t>(value % 128);
    value /= 128;
    if (value) digit |= 0x80;
    out[n++] = digit;
  } while (value && n < 4);
  return value ? 0 : n;
}

} // namespace

MqttRouter::MqttRouter()
    : credentialsEnabled_(false), authRejected_(false), willPublished_(false),
      retainedUpdated_(false), anonymousId_(0) {
  memset(clients_, 0, sizeof(clients_));
  memset(subscriptions_, 0, sizeof(subscriptions_));
  memset(retained_, 0, sizeof(retained_));
  credentialsUser_[0] = '\0';
  credentialsPass_[0] = '\0';
}

int8_t MqttRouter::attach(PacketSink *transport) {
  if (!transport) return -1;
  for (uint8_t i = 0; i < MAX_CLIENTS; ++i) {
    if (!clients_[i].allocated) {
      ClientSlot &c = clients_[i];
      memset(&c, 0, sizeof(c));
      c.transport = transport;
      c.allocated = true;
      return static_cast<int8_t>(i);
    }
  }
  return -1;
}

void MqttRouter::detach(uint8_t slot) {
  if (slot >= MAX_CLIENTS || !clients_[slot].allocated) return;
  if (clients_[slot].connected && !clients_[slot].cleanDisconnect)
    publishWill(slot);
  removeClientSubscriptions(slot);
  memset(&clients_[slot], 0, sizeof(clients_[slot]));
}

void MqttRouter::setCredentials(const char *user, const char *pass) {
  if (!user || !pass) {
    credentialsEnabled_ = false;
    credentialsUser_[0] = '\0';
    credentialsPass_[0] = '\0';
    return;
  }
  credentialsEnabled_ = user[0] != '\0' && pass[0] != '\0';
  strncpy(credentialsUser_, user, sizeof(credentialsUser_) - 1);
  credentialsUser_[sizeof(credentialsUser_) - 1] = '\0';
  strncpy(credentialsPass_, pass, sizeof(credentialsPass_) - 1);
  credentialsPass_[sizeof(credentialsPass_) - 1] = '\0';
  if (!credentialsEnabled_) {
    credentialsUser_[0] = '\0';
    credentialsPass_[0] = '\0';
  }
}

bool MqttRouter::takeAuthRejected() {
  const bool value = authRejected_;
  authRejected_ = false;
  return value;
}

bool MqttRouter::takeWillPublished() {
  const bool value = willPublished_;
  willPublished_ = false;
  return value;
}

bool MqttRouter::takeRetainedUpdated() {
  const bool value = retainedUpdated_;
  retainedUpdated_ = false;
  return value;
}

uint8_t MqttRouter::connectedClients() const {
  uint8_t count = 0;
  for (uint8_t i = 0; i < MAX_CLIENTS; ++i) count += clients_[i].connected ? 1 : 0;
  return count;
}

uint8_t MqttRouter::activeSubscriptions() const {
  uint8_t count = 0;
  for (uint8_t i = 0; i < MAX_SUBSCRIPTIONS; ++i) count += subscriptions_[i].used ? 1 : 0;
  return count;
}

bool MqttRouter::push(ClientSlot &client, uint8_t byte) {
  if (client.rxCount == MAX_PACKET_SIZE) return false;
  client.rx[(client.rxHead + client.rxCount) % MAX_PACKET_SIZE] = byte;
  ++client.rxCount;
  return true;
}

uint8_t MqttRouter::peek(const ClientSlot &client, size_t offset) const {
  return client.rx[(client.rxHead + offset) % MAX_PACKET_SIZE];
}

uint8_t MqttRouter::pop(ClientSlot &client) {
  const uint8_t value = client.rx[client.rxHead];
  client.rxHead = (client.rxHead + 1) % MAX_PACKET_SIZE;
  --client.rxCount;
  return value;
}

bool MqttRouter::feed(uint8_t slot, const uint8_t *bytes, size_t length) {
  if (slot >= MAX_CLIENTS || !clients_[slot].allocated || (!bytes && length)) return false;
  ClientSlot &c = clients_[slot];
  for (size_t i = 0; i < length; ++i) {
    if (!push(c, bytes[i])) return false;
  }
  return processPackets(slot);
}

bool MqttRouter::processPackets(uint8_t slot) {
  ClientSlot &c = clients_[slot];
  while (c.allocated && c.rxCount >= 2) {
    size_t remaining = 0;
    size_t headerLength = 1;
    size_t multiplier = 1;
    uint8_t digit = 0;
    unsigned n = 0;
    do {
      if (headerLength >= c.rxCount) return true;
      if (n == 4) return false;
      digit = peek(c, headerLength++);
      remaining += static_cast<size_t>(digit & 0x7f) * multiplier;
      multiplier *= 128;
      ++n;
    } while (digit & 0x80);

    const size_t total = headerLength + remaining;
    if (total > MAX_PACKET_SIZE) return false;
    if (c.rxCount < total) return true;

    uint8_t packet[MAX_PACKET_SIZE];
    for (size_t i = 0; i < total; ++i) packet[i] = pop(c);
    if (!processPacket(slot, packet, total, remaining)) return false;
  }
  return true;
}

bool MqttRouter::processPacket(uint8_t slot, const uint8_t *packet, size_t length,
                               size_t remainingLength) {
  const uint8_t type = packet[0] >> 4;
  const uint8_t flags = packet[0] & 0x0f;
  if (!clients_[slot].connected) {
    if (type != 1) return false;
    return handleConnect(slot, packet, length);
  }

  switch (type) {
    case 3: return handlePublish(slot, packet, length, remainingLength);
    case 8: return handleSubscribe(slot, packet, length, remainingLength);
    case 10: return handleUnsubscribe(slot, packet, length, remainingLength);
    case 12: {
      static const uint8_t pingresp[] = {0xD0, 0x00};
      return flags == 0 && remainingLength == 0 && send(slot, pingresp, sizeof(pingresp));
    }
    case 14:
      if (flags != 0 || remainingLength != 0) return false;
      closeSlot(slot, true);
      return true;
    // QoS 1/2 acknowledgement packets are not expected: this broker grants
    // and emits QoS 0 only. Treat other client control packets as unsupported.
    default: return false;
  }
}

bool MqttRouter::handleConnect(uint8_t slot, const uint8_t *packet, size_t length) {
  if (packet[0] != 0x10) return false;
  size_t header = 0, remaining = 0;
  if (!decodeRemaining(packet, length, header, remaining)) return false;
  (void)remaining;
  const size_t end = length;
  size_t pos = header;
  const uint8_t *field = 0;
  size_t fieldLength = 0;
  if (!readField(packet, end, pos, &field, fieldLength) || fieldLength != 4 ||
      memcmp(field, "MQTT", 4) != 0 || pos + 4 > end || packet[pos++] != 4) return false;
  const uint8_t connectFlags = packet[pos++];
  if ((connectFlags & 1) || ((connectFlags & 0x40) && !(connectFlags & 0x80))) return false;
  const bool cleanSession = (connectFlags & 0x02) != 0;
  const bool willFlag = (connectFlags & 0x04) != 0;
  const bool willRetain = (connectFlags & 0x20) != 0;
  const uint8_t willQos = (connectFlags >> 3) & 0x03;
  if (willQos == 3 || (!willFlag && (connectFlags & 0x38))) return false;
  if (pos + 2 > end) return false; // Keep Alive
  pos += 2;

  const uint8_t *clientId = 0;
  size_t clientIdLength = 0;
  if (!readField(packet, end, pos, &clientId, clientIdLength) ||
      clientIdLength >= MAX_CLIENT_ID_LENGTH ||
      (!clientIdLength && !cleanSession) ||
      (clientIdLength && memchr(clientId, '\0', clientIdLength))) return false;
  const uint8_t *willTopic = 0;
  size_t willTopicLength = 0;
  const uint8_t *willPayload = 0;
  size_t willPayloadLength = 0;
  if (willFlag) {
    if (!readField(packet, end, pos, &willTopic, willTopicLength) ||
        !readField(packet, end, pos, &willPayload, willPayloadLength)) return false;
    if (!willTopicLength || willTopicLength >= MAX_TOPIC_LENGTH ||
        willPayloadLength > MAX_RETAINED_PAYLOAD ||
        !validTopic(reinterpret_cast<const char *>(willTopic), willTopicLength)) return false;
  }
  const uint8_t *username = 0;
  size_t usernameLength = 0;
  const uint8_t *password = 0;
  size_t passwordLength = 0;
  if (connectFlags & 0x80) {
    if (!readField(packet, end, pos, &username, usernameLength)) return false;
  }
  if (connectFlags & 0x40) {
    if (!readField(packet, end, pos, &password, passwordLength)) return false;
  }
  if (pos != end) return false;
  bool authorized = true;
  if (credentialsEnabled_) {
    authorized = (connectFlags & 0xC0) == 0xC0 &&
                 usernameLength == strlen(credentialsUser_) &&
                 passwordLength == strlen(credentialsPass_) &&
                 memcmp(username, credentialsUser_, usernameLength) == 0 &&
                 memcmp(password, credentialsPass_, passwordLength) == 0;
  }
  if (!authorized) {
    static const uint8_t authConnack[] = {0x20, 0x02, 0x00, 0x05};
    send(slot, authConnack, sizeof(authConnack));
    authRejected_ = true;
    closeSlot(slot, true);
    return false;
  }

  char assignedId[MAX_CLIENT_ID_LENGTH];
  if (clientIdLength == 0) {
    ++anonymousId_;
    snprintf(assignedId, sizeof(assignedId), "anon-%u", static_cast<unsigned>(anonymousId_));
  } else {
    memcpy(assignedId, clientId, clientIdLength);
    assignedId[clientIdLength] = '\0';
  }
  for (uint8_t i = 0; i < MAX_CLIENTS; ++i) {
    if (i != slot && clients_[i].allocated && clients_[i].connected &&
        strcmp(clients_[i].clientId, assignedId) == 0) {
      closeSlot(i);
    }
  }
  strncpy(clients_[slot].clientId, assignedId, sizeof(clients_[slot].clientId) - 1);
  clients_[slot].clientId[sizeof(clients_[slot].clientId) - 1] = '\0';
  clients_[slot].cleanDisconnect = false;
  clients_[slot].willFlag = willFlag;
  clients_[slot].willRetain = willRetain;
  clients_[slot].willPayloadLength = 0;
  clients_[slot].willTopic[0] = '\0';
  if (willFlag) {
    memcpy(clients_[slot].willTopic, willTopic, willTopicLength);
    clients_[slot].willTopic[willTopicLength] = '\0';
    memcpy(clients_[slot].willPayload, willPayload, willPayloadLength);
    clients_[slot].willPayloadLength = willPayloadLength;
  }
  clients_[slot].connected = true;
  static const uint8_t connack[] = {0x20, 0x02, 0x00, 0x00};
  return send(slot, connack, sizeof(connack));
}

bool MqttRouter::handleSubscribe(uint8_t slot, const uint8_t *packet, size_t length,
                                 size_t remainingLength) {
  if (packet[0] != 0x82) return false;
  size_t header = 0, remaining = 0;
  if (!decodeRemaining(packet, length, header, remaining) || remaining != remainingLength || remaining < 5)
    return false;
  size_t pos = header;
  uint16_t packetId = 0;
  if (!readU16(packet, length, pos, packetId) || packetId == 0) return false;
  uint8_t returnCodes[MAX_PACKET_SIZE];
  size_t codeCount = 0;
  size_t numberOfFilters = 0;
  while (pos < length) {
    const uint8_t *filterBytes = 0;
    size_t filterLength = 0;
    if (!readField(packet, length, pos, &filterBytes, filterLength) || pos >= length) return false;
    const uint8_t requestedQos = packet[pos++];
    uint8_t grant = 0x80;
    if (requestedQos <= 2 && filterLength < MAX_TOPIC_LENGTH &&
        validFilter(reinterpret_cast<const char *>(filterBytes), filterLength)) {
      char filter[MAX_TOPIC_LENGTH];
      memcpy(filter, filterBytes, filterLength);
      filter[filterLength] = '\0';
      if (addSubscription(slot, filter, requestedQos)) grant = 0x00; // broker only grants QoS 0
    }
    if (codeCount >= sizeof(returnCodes)) return false;
    returnCodes[codeCount++] = grant;
    ++numberOfFilters;
  }
  if (!numberOfFilters) return false;
  const size_t subackRemaining = 2 + codeCount;
  uint8_t ack[MAX_PACKET_SIZE];
  ack[0] = 0x90;
  const size_t encoded = encodeRemaining(subackRemaining, ack + 1);
  if (!encoded || 1 + encoded + subackRemaining > sizeof(ack)) return false;
  size_t ackLen = 1 + encoded;
  ack[ackLen++] = static_cast<uint8_t>(packetId >> 8);
  ack[ackLen++] = static_cast<uint8_t>(packetId);
  memcpy(ack + ackLen, returnCodes, codeCount);
  ackLen += codeCount;
  if (!send(slot, ack, ackLen)) return false;
  pos = header;
  (void)readU16(packet, length, pos, packetId);
  while (pos < length) {
    const uint8_t *filterBytes = 0;
    size_t filterLength = 0;
    if (!readField(packet, length, pos, &filterBytes, filterLength)) break;
    ++pos;
    char filter[MAX_TOPIC_LENGTH];
    if (filterLength < sizeof(filter)) {
      memcpy(filter, filterBytes, filterLength);
      filter[filterLength] = '\0';
      deliverRetained(slot, filter);
    }
  }
  return true;
}

bool MqttRouter::handleUnsubscribe(uint8_t slot, const uint8_t *packet, size_t length,
                                   size_t remainingLength) {
  if (packet[0] != 0xA2) return false;
  size_t header = 0, remaining = 0;
  if (!decodeRemaining(packet, length, header, remaining) || remaining != remainingLength || remaining < 4)
    return false;
  size_t pos = header;
  uint16_t packetId = 0;
  if (!readU16(packet, length, pos, packetId) || packetId == 0) return false;
  size_t count = 0;
  while (pos < length) {
    const uint8_t *filterBytes = 0;
    size_t filterLength = 0;
    if (!readField(packet, length, pos, &filterBytes, filterLength) ||
        !filterLength || filterLength >= MAX_TOPIC_LENGTH ||
        !validFilter(reinterpret_cast<const char *>(filterBytes), filterLength)) return false;
    char filter[MAX_TOPIC_LENGTH];
    memcpy(filter, filterBytes, filterLength);
    filter[filterLength] = '\0';
    removeSubscription(slot, filter);
    ++count;
  }
  if (!count) return false;
  const uint8_t unsuback[] = {0xB0, 0x02,
                              static_cast<uint8_t>(packetId >> 8),
                              static_cast<uint8_t>(packetId)};
  return send(slot, unsuback, sizeof(unsuback));
}

bool MqttRouter::handlePublish(uint8_t slot, const uint8_t *packet, size_t length,
                               size_t remainingLength) {
  const uint8_t qos = (packet[0] >> 1) & 0x03;
  const bool duplicate = (packet[0] & 0x08) != 0;
  const bool retain = (packet[0] & 0x01) != 0;
  if (qos != 0 || duplicate) return false;
  size_t header = 0, remaining = 0;
  if (!decodeRemaining(packet, length, header, remaining) || remaining != remainingLength) return false;
  size_t pos = header;
  const uint8_t *topicBytes = 0;
  size_t topicLength = 0;
  if (!readField(packet, length, pos, &topicBytes, topicLength) ||
      !validTopic(reinterpret_cast<const char *>(topicBytes), topicLength)) return false;
  char topic[MAX_TOPIC_LENGTH];
  memcpy(topic, topicBytes, topicLength);
  topic[topicLength] = '\0';
  const uint8_t *payload = packet + pos;
  const size_t payloadLength = length - pos;

  if (retain) {
    if (payloadLength == 0) {
      removeRetained(topic);
      retainedUpdated_ = true;
    } else if (payloadLength <= MAX_RETAINED_PAYLOAD) {
      setRetained(topic, payload, payloadLength);
      retainedUpdated_ = true;
    }
  }

  // One delivery per subscribed client, even if multiple filters match. QoS is
  // always 0.
  for (uint8_t client = 0; client < MAX_CLIENTS; ++client) {
    if (!clients_[client].allocated || !clients_[client].connected) continue;
    bool matches = false;
    for (uint8_t i = 0; i < MAX_SUBSCRIPTIONS; ++i) {
      const Subscription &s = subscriptions_[i];
      if (s.used && s.clientSlot == client && topicMatches(s.filter, topic)) {
        matches = true;
        break;
      }
    }
    if (matches) publishTo(client, topic, payload, payloadLength, false);
  }
  (void)slot; // QoS 0 has no PUBACK; publisher need not be a subscriber.
  return true;
}

bool MqttRouter::addSubscription(uint8_t slot, const char *filter, uint8_t qos) {
  int8_t freeIndex = -1;
  for (uint8_t i = 0; i < MAX_SUBSCRIPTIONS; ++i) {
    Subscription &s = subscriptions_[i];
    if (s.used && s.clientSlot == slot && strcmp(s.filter, filter) == 0) {
      s.qos = qos;
      return true;
    }
    if (!s.used && freeIndex < 0) freeIndex = static_cast<int8_t>(i);
  }
  if (freeIndex < 0) return false;
  Subscription &s = subscriptions_[freeIndex];
  s.used = true;
  s.clientSlot = slot;
  s.qos = qos;
  strncpy(s.filter, filter, sizeof(s.filter) - 1);
  s.filter[sizeof(s.filter) - 1] = '\0';
  return true;
}

void MqttRouter::removeSubscription(uint8_t slot, const char *filter) {
  for (uint8_t i = 0; i < MAX_SUBSCRIPTIONS; ++i) {
    Subscription &s = subscriptions_[i];
    if (s.used && s.clientSlot == slot && strcmp(s.filter, filter) == 0)
      memset(&s, 0, sizeof(s));
  }
}

void MqttRouter::removeClientSubscriptions(uint8_t slot) {
  for (uint8_t i = 0; i < MAX_SUBSCRIPTIONS; ++i) {
    if (subscriptions_[i].used && subscriptions_[i].clientSlot == slot)
      memset(&subscriptions_[i], 0, sizeof(subscriptions_[i]));
  }
}

bool MqttRouter::publishTo(uint8_t slot, const char *topic, const uint8_t *payload,
                           size_t payloadLength, bool retain) {
  const size_t topicLength = strlen(topic);
  const size_t remaining = 2 + topicLength + payloadLength;
  uint8_t packet[MAX_PACKET_SIZE];
  packet[0] = retain ? 0x31 : 0x30; // PUBLISH QoS 0
  const size_t encoded = encodeRemaining(remaining, packet + 1);
  const size_t headerLength = 1 + encoded;
  if (!encoded || headerLength + remaining > sizeof(packet)) return false;
  size_t pos = headerLength;
  packet[pos++] = static_cast<uint8_t>(topicLength >> 8);
  packet[pos++] = static_cast<uint8_t>(topicLength);
  memcpy(packet + pos, topic, topicLength);
  pos += topicLength;
  if (payloadLength) memcpy(packet + pos, payload, payloadLength);
  return send(slot, packet, pos + payloadLength);
}

void MqttRouter::closeSlot(uint8_t slot, bool cleanDisconnect) {
  if (slot >= MAX_CLIENTS || !clients_[slot].allocated) return;
  ClientSlot &c = clients_[slot];
  c.cleanDisconnect = cleanDisconnect;
  if (c.connected && !cleanDisconnect) publishWill(slot);
  if (cleanDisconnect) c.willFlag = false;
  removeClientSubscriptions(slot);
  c.connected = false;
  c.clientId[0] = '\0';
  c.rxHead = 0;
  c.rxCount = 0;
  if (c.transport) c.transport->closeTransport();
}

void MqttRouter::publishWill(uint8_t slot) {
  if (slot >= MAX_CLIENTS) return;
  ClientSlot &c = clients_[slot];
  if (!c.connected || !c.willFlag) return;
  willPublished_ = true;
  if (c.willRetain) {
    setRetained(c.willTopic, c.willPayload, c.willPayloadLength);
    retainedUpdated_ = true;
  }
  for (uint8_t client = 0; client < MAX_CLIENTS; ++client) {
    if (client == slot || !clients_[client].allocated || !clients_[client].connected)
      continue;
    bool matches = false;
    for (uint8_t i = 0; i < MAX_SUBSCRIPTIONS; ++i) {
      Subscription &s = subscriptions_[i];
      if (s.used && s.clientSlot == client && topicMatches(s.filter, c.willTopic)) {
        matches = true;
        break;
      }
    }
    if (matches)
      publishTo(client, c.willTopic, c.willPayload, c.willPayloadLength, false);
  }
  c.willFlag = false;
}

void MqttRouter::setRetained(const char *topic, const uint8_t *payload,
                             size_t payloadLength) {
  if (!topic[0] || payloadLength > MAX_RETAINED_PAYLOAD) return;
  for (uint8_t i = 0; i < MAX_RETAINED; ++i) {
    if (retained_[i].used && strcmp(retained_[i].topic, topic) == 0) {
      memcpy(retained_[i].payload, payload, payloadLength);
      retained_[i].payloadLength = payloadLength;
      return;
    }
  }
  for (uint8_t i = 0; i < MAX_RETAINED; ++i) {
    if (!retained_[i].used) {
      retained_[i].used = true;
      strncpy(retained_[i].topic, topic, MAX_TOPIC_LENGTH - 1);
      retained_[i].topic[MAX_TOPIC_LENGTH - 1] = '\0';
      memcpy(retained_[i].payload, payload, payloadLength);
      retained_[i].payloadLength = payloadLength;
      return;
    }
  }
}

void MqttRouter::removeRetained(const char *topic) {
  for (uint8_t i = 0; i < MAX_RETAINED; ++i) {
    if (retained_[i].used && strcmp(retained_[i].topic, topic) == 0)
      memset(&retained_[i], 0, sizeof(retained_[i]));
  }
}

void MqttRouter::deliverRetained(uint8_t slot, const char *filter) {
  for (uint8_t i = 0; i < MAX_RETAINED; ++i) {
    RetainedMessage &r = retained_[i];
    if (r.used && topicMatches(filter, r.topic))
      publishTo(slot, r.topic, r.payload, r.payloadLength, true);
  }
}

bool MqttRouter::send(uint8_t slot, const uint8_t *packet, size_t length) {
  if (slot >= MAX_CLIENTS || !clients_[slot].allocated || !clients_[slot].transport)
    return false;
  if (clients_[slot].transport->sendMqttPacket(packet, length)) return true;
  closeSlot(slot, false);
  return false;
}

MqttRouter &defaultMqttRouter() {
  static MqttRouter router;
  return router;
}

} // namespace ESPAtomosMqtt
