#include <WiFi.h>
#include <MqttWsServer.h>

const char *WIFI_SSID = "Atomos";
const char *WIFI_PASSWORD = "Semsenha28";

ESPAtomosMqtt::MqttWsServer mqttWs(9001);

void setup() {
  Serial.begin(115200);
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
  mqttWs.begin();
  Serial.println("PoC WebSocket MQTT escutando em :9001/mqtt");
}

void loop() {
  mqttWs.loop();
  delay(1);
}
