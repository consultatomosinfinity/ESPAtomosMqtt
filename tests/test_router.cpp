#include "MqttRouter.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <vector>

using namespace ESPAtomosMqtt;

class Capture : public PacketSink {
public:
  std::vector<std::vector<uint8_t> > packets;
  bool closed;
  Capture() : closed(false) {}
  bool sendMqttPacket(const uint8_t *p, size_t n) override {
    packets.push_back(std::vector<uint8_t>(p, p + n));
    return true;
  }
  void closeTransport() override { closed = true; }
};

static void appendString(std::vector<uint8_t> &v, const char *s) {
  const size_t n = strlen(s);
  v.push_back(static_cast<uint8_t>(n >> 8));
  v.push_back(static_cast<uint8_t>(n));
  v.insert(v.end(), s, s + n);
}

static void appendRemaining(std::vector<uint8_t> &v, size_t n) {
  do {
    uint8_t b = static_cast<uint8_t>(n % 128);
    n /= 128;
    if (n) b |= 0x80;
    v.push_back(b);
  } while (n);
}

static std::vector<uint8_t> connectPacket(const char *id) {
  std::vector<uint8_t> body;
  appendString(body, "MQTT");
  body.push_back(4); // MQTT 3.1.1
  body.push_back(2); // Clean Session
  body.push_back(0);
  body.push_back(60);
  appendString(body, id);
  std::vector<uint8_t> p(1, 0x10);
  appendRemaining(p, body.size());
  p.insert(p.end(), body.begin(), body.end());
  return p;
}

static std::vector<uint8_t> subscribePacket(uint16_t id, const char *filter) {
  std::vector<uint8_t> body;
  body.push_back(static_cast<uint8_t>(id >> 8));
  body.push_back(static_cast<uint8_t>(id));
  appendString(body, filter);
  body.push_back(0); // request QoS 0
  std::vector<uint8_t> p(1, 0x82);
  appendRemaining(p, body.size());
  p.insert(p.end(), body.begin(), body.end());
  return p;
}

static std::vector<uint8_t> unsubscribePacket(uint16_t id, const char *filter) {
  std::vector<uint8_t> body;
  body.push_back(static_cast<uint8_t>(id >> 8));
  body.push_back(static_cast<uint8_t>(id));
  appendString(body, filter);
  std::vector<uint8_t> p(1, 0xA2);
  appendRemaining(p, body.size());
  p.insert(p.end(), body.begin(), body.end());
  return p;
}

static std::vector<uint8_t> publishPacket(const char *topic, const char *payload) {
  std::vector<uint8_t> body;
  appendString(body, topic);
  body.insert(body.end(), payload, payload + strlen(payload));
  std::vector<uint8_t> p(1, 0x30); // PUBLISH QoS 0
  appendRemaining(p, body.size());
  p.insert(p.end(), body.begin(), body.end());
  return p;
}

static bool feed(MqttRouter &r, int8_t slot, const std::vector<uint8_t> &p) {
  return r.feed(static_cast<uint8_t>(slot), p.data(), p.size());
}

int main() {
  MqttRouter router;
  Capture publisher, subscriber;
  const int8_t pubSlot = router.attach(&publisher);
  const int8_t subSlot = router.attach(&subscriber);
  assert(pubSlot >= 0 && subSlot >= 0 && pubSlot != subSlot);

  assert(feed(router, pubSlot, connectPacket("panel-pub")));
  assert(feed(router, subSlot, connectPacket("panel-sub")));
  assert(router.connectedClients() == 2);
  const std::vector<uint8_t> connack = {0x20, 0x02, 0x00, 0x00};
  assert(publisher.packets.back() == connack && subscriber.packets.back() == connack);

  const char *filter = "casa/+/cabine/#";
  assert(feed(router, subSlot, subscribePacket(7, filter)));
  const std::vector<uint8_t> suback = {0x90, 0x03, 0x00, 0x07, 0x00};
  assert(subscriber.packets.back() == suback);
  assert(router.activeSubscriptions() == 1);
  const char *exactFilter = "casa/sala/cabine/state";
  assert(feed(router, subSlot, subscribePacket(8, exactFilter)));
  assert((subscriber.packets.back() == std::vector<uint8_t>{0x90, 0x03, 0x00, 0x08, 0x00}));
  assert(router.activeSubscriptions() == 2);

  const std::vector<uint8_t> statePublish = publishPacket("casa/sala/cabine/state", "online");
  assert(router.feed(static_cast<uint8_t>(pubSlot), statePublish.data(), 3));
  assert(subscriber.packets.size() == 3); // cabeçalho/pacote MQTT ainda incompleto
  assert(router.feed(static_cast<uint8_t>(pubSlot), statePublish.data() + 3,
                     statePublish.size() - 3));
  assert(subscriber.packets.size() == 4); // uma entrega, embora dois filtros casem
  const std::vector<uint8_t> expectedPublish = {
    0x30, 0x1e, 0x00, 0x16,
    'c','a','s','a','/','s','a','l','a','/','c','a','b','i','n','e','/','s','t','a','t','e',
    'o','n','l','i','n','e'
  };
  assert(subscriber.packets.back() == expectedPublish);
  assert(feed(router, pubSlot, publishPacket("casa/sala/cabine", "")));
  assert(subscriber.packets.size() == 5); // `.../#` casa também zero níveis após a barra

  const size_t beforeNonMatch = subscriber.packets.size();
  assert(feed(router, pubSlot, publishPacket("casa/sala/andar/state", "ignored")));
  assert(subscriber.packets.size() == beforeNonMatch);

  const std::vector<uint8_t> pingreq = {0xC0, 0x00};
  const std::vector<uint8_t> pingresp = {0xD0, 0x00};
  assert(feed(router, subSlot, pingreq));
  assert(subscriber.packets.back() == pingresp);

  assert(feed(router, subSlot, unsubscribePacket(8, filter)));
  const std::vector<uint8_t> unsuback = {0xB0, 0x02, 0x00, 0x08};
  assert(subscriber.packets.back() == unsuback);
  assert(router.activeSubscriptions() == 1);
  assert(feed(router, subSlot, unsubscribePacket(9, exactFilter)));
  assert((subscriber.packets.back() == std::vector<uint8_t>{0xB0, 0x02, 0x00, 0x09}));
  assert(router.activeSubscriptions() == 0);
  const size_t beforeUnsubscribedPublish = subscriber.packets.size();
  assert(feed(router, pubSlot, publishPacket("casa/sala/cabine/state", "offline")));
  assert(subscriber.packets.size() == beforeUnsubscribedPublish);

  const std::vector<uint8_t> disconnect = {0xE0, 0x00};
  assert(feed(router, subSlot, disconnect));
  assert(subscriber.closed);
  assert(router.connectedClients() == 1);
  router.detach(static_cast<uint8_t>(subSlot));

  Capture slots[MqttRouter::MAX_CLIENTS + 1];
  MqttRouter capacityTest;
  for (uint8_t i = 0; i < MqttRouter::MAX_CLIENTS; ++i)
    assert(capacityTest.attach(&slots[i]) >= 0);
  assert(capacityTest.attach(&slots[MqttRouter::MAX_CLIENTS]) < 0);

  MqttRouter systemTopicRouter;
  Capture wildcardSubscriber, systemPublisher;
  const int8_t wildcardSlot = systemTopicRouter.attach(&wildcardSubscriber);
  const int8_t systemPubSlot = systemTopicRouter.attach(&systemPublisher);
  assert(feed(systemTopicRouter, wildcardSlot, connectPacket("wildcard")));
  assert(feed(systemTopicRouter, systemPubSlot, connectPacket("sys-pub")));
  assert(feed(systemTopicRouter, wildcardSlot, subscribePacket(1, "#")));
  const size_t afterWildcardSuback = wildcardSubscriber.packets.size();
  assert(feed(systemTopicRouter, systemPubSlot, publishPacket("$SYS/uptime", "1")));
  assert(wildcardSubscriber.packets.size() == afterWildcardSuback);
  assert(feed(systemTopicRouter, systemPubSlot, publishPacket("casa/test", "ok")));
  assert(wildcardSubscriber.packets.size() == afterWildcardSuback + 1);

  MqttRouter longAckRouter;
  Capture longAckClient;
  const int8_t longAckSlot = longAckRouter.attach(&longAckClient);
  assert(feed(longAckRouter, longAckSlot, connectPacket("long-ack")));
  std::vector<uint8_t> manyFiltersBody;
  manyFiltersBody.push_back(0x00);
  manyFiltersBody.push_back(0x63);
  for (size_t i = 0; i < 126; ++i) {
    appendString(manyFiltersBody, "x");
    manyFiltersBody.push_back(0);
  }
  std::vector<uint8_t> manyFilters(1, 0x82);
  appendRemaining(manyFilters, manyFiltersBody.size());
  manyFilters.insert(manyFilters.end(), manyFiltersBody.begin(), manyFiltersBody.end());
  assert(manyFilters.size() <= MqttRouter::MAX_PACKET_SIZE);
  assert(feed(longAckRouter, longAckSlot, manyFilters));
  const std::vector<uint8_t> &longSuback = longAckClient.packets.back();
  assert(longSuback.size() == 131);
  assert(longSuback[0] == 0x90 && longSuback[1] == 0x80 && longSuback[2] == 0x01);

  puts("PASS: shared router CONNECT/SUBACK/PUBLISH/#,+/dedupe/UNSUBACK/PINGRESP/DISCONNECT/MAX_CLIENTS");
  return 0;
}
