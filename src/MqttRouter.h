#pragma once
#include "MqttTransport.h"
#include <stddef.h>
#include <stdint.h>

namespace ESPAtomosMqtt {

class MqttRouter {
public:
  static const uint8_t MAX_CLIENTS = 8;           // TCP + WS em conjunto
  static const uint8_t MAX_SUBSCRIPTIONS = 32;    // total, filtros duplicados atualizam
  static const size_t MAX_PACKET_SIZE = 512;      // pacote MQTT inteiro
  static const size_t MAX_TOPIC_LENGTH = 96;      // inclui NUL
  static const size_t MAX_CLIENT_ID_LENGTH = 40;  // inclui NUL
  static const uint8_t MAX_RETAINED = 16;
  static const size_t MAX_RETAINED_PAYLOAD = 128;
  static const size_t MAX_CREDENTIAL_LENGTH = 64;

  MqttRouter();
  int8_t attach(PacketSink *transport);
  void detach(uint8_t slot);
  bool feed(uint8_t slot, const uint8_t *bytes, size_t length);
  uint8_t connectedClients() const;
  uint8_t activeSubscriptions() const;
  void setCredentials(const char *user, const char *pass);
  bool takeAuthRejected();
  bool takeWillPublished();
  bool takeRetainedUpdated();

private:
  struct ClientSlot {
    PacketSink *transport;
    bool allocated;
    bool connected;
    bool cleanDisconnect;
    bool willFlag;
    bool willRetain;
    char willTopic[MAX_TOPIC_LENGTH];
    uint8_t willPayload[MAX_RETAINED_PAYLOAD];
    size_t willPayloadLength;
    char clientId[MAX_CLIENT_ID_LENGTH];
    uint8_t rx[MAX_PACKET_SIZE];
    size_t rxHead;
    size_t rxCount;
  };

  struct Subscription {
    bool used;
    uint8_t clientSlot;
    uint8_t qos;
    char filter[MAX_TOPIC_LENGTH];
  };

  struct RetainedMessage {
    bool used;
    char topic[MAX_TOPIC_LENGTH];
    uint8_t payload[MAX_RETAINED_PAYLOAD];
    size_t payloadLength;
  };

  bool push(ClientSlot &client, uint8_t byte);
  uint8_t peek(const ClientSlot &client, size_t offset) const;
  uint8_t pop(ClientSlot &client);
  bool processPackets(uint8_t slot);
  bool processPacket(uint8_t slot, const uint8_t *packet, size_t length,
                     size_t remainingLength);
  bool handleConnect(uint8_t slot, const uint8_t *packet, size_t length);
  bool handleSubscribe(uint8_t slot, const uint8_t *packet, size_t length,
                       size_t remainingLength);
  bool handleUnsubscribe(uint8_t slot, const uint8_t *packet, size_t length,
                         size_t remainingLength);
  bool handlePublish(uint8_t slot, const uint8_t *packet, size_t length,
                     size_t remainingLength);
  bool addSubscription(uint8_t slot, const char *filter, uint8_t qos);
  void removeSubscription(uint8_t slot, const char *filter);
  void removeClientSubscriptions(uint8_t slot);
  bool publishTo(uint8_t slot, const char *topic, const uint8_t *payload,
                 size_t payloadLength, bool retain = false);
  void closeSlot(uint8_t slot, bool cleanDisconnect = false);
  bool send(uint8_t slot, const uint8_t *packet, size_t length);
  void publishWill(uint8_t slot);
  void setRetained(const char *topic, const uint8_t *payload, size_t payloadLength);
  void removeRetained(const char *topic);
  void deliverRetained(uint8_t slot, const char *filter);

  ClientSlot clients_[MAX_CLIENTS];
  Subscription subscriptions_[MAX_SUBSCRIPTIONS];
  RetainedMessage retained_[MAX_RETAINED];
  char credentialsUser_[MAX_CREDENTIAL_LENGTH];
  char credentialsPass_[MAX_CREDENTIAL_LENGTH];
  bool credentialsEnabled_;
  bool authRejected_;
  bool willPublished_;
  bool retainedUpdated_;
  uint16_t anonymousId_;
};

// Um roteador compartilhado implícito para compatibilidade dos construtores
// sem argumento. UnifiedBroker deve preferir injetar um MqttRouter explícito.
MqttRouter &defaultMqttRouter();

} // namespace ESPAtomosMqtt
