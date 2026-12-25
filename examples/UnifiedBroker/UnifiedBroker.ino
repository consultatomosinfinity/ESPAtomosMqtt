#include <WiFi.h>
#include <MqttRouter.h>
#include <MqttTcpServer.h>
#include <MqttWsServer.h>

const char *WIFI_SSID = "";
const char *WIFI_PASSWORD = "";

// Um só roteador, compartilhado por todos os transportes.
ESPAtomosMqtt::MqttRouter mqttRouter;
ESPAtomosMqtt::MqttTcpServer mqttTcp(mqttRouter, 1883);
ESPAtomosMqtt::MqttWsServer mqttWs(mqttRouter, 9001);

void setup() {
  Serial.begin(115200);
  // mqttRouter.setCredentials("usuario", "senha");
  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);

  Serial.print("Conectando ao Wi-Fi");
  while (WiFi.status() != WL_CONNECTED) {
    delay(300);
    Serial.print('.');
  }
  Serial.println();
  Serial.print("IP: ");
  Serial.println(WiFi.localIP());

  mqttTcp.begin();
  mqttWs.begin();
  Serial.println("Broker MQTT unificado ativo:");
  Serial.println("  TCP       :1883");
  Serial.println("  WebSocket :9001/mqtt (subprotocolo mqtt)");
  Serial.println("Limites: 8 clientes TCP+WS em conjunto; até 4 sessões WS.");
}

void loop() {
  // Ambas as tasks são chamadas no loop Arduino; o roteador não exige mutex.
  mqttTcp.loop();
  mqttWs.loop();
  if (mqttRouter.takeAuthRejected())
    Serial.println("MQTT: conexao recusada por autenticacao");
  if (mqttRouter.takeWillPublished())
    Serial.println("MQTT: LWT publicado");
  if (mqttRouter.takeRetainedUpdated())
    Serial.println("MQTT: mensagem Retained atualizada/removida");
  delay(1);
}
