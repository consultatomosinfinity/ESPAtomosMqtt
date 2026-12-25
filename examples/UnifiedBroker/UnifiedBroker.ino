#include <WiFi.h>
#include <WebServer.h>
#include <Preferences.h>
#include <ESPmDNS.h>
#include <MqttRouter.h>
#include <MqttTcpServer.h>
#include <MqttWsServer.h>

const char *WIFI_SSID = "";
const char *WIFI_PASSWORD = "";

ESPAtomosMqtt::MqttRouter mqttRouter;
ESPAtomosMqtt::MqttTcpServer mqttTcp(mqttRouter, 1883);
ESPAtomosMqtt::MqttWsServer mqttWs(mqttRouter, 9001);
WebServer configServer(80);
Preferences preferences;

bool authEnabled = false;
String mqttUser;
String mqttPass;
bool webAuthEn = false;
String webUser = "admin";
String webPass;

bool staticIpEn = false;
String staticIp;
String gateway;
String subnet = "255.255.255.0";
String dns1 = "192.168.15.1";
String mdnsHost = "atomos-broker";
String networkMode = "AP";
bool restartScheduled = false;
uint32_t restartAt = 0;

const char INDEX_PAGE[] PROGMEM = R"rawliteral(
<!doctype html><html lang="pt-BR"><head><meta charset="utf-8"><meta name="viewport"
content="width=device-width,initial-scale=1"><title>ESPAtomosMqtt</title>
<style>
:root{color-scheme:dark}body{margin:0;background:#10141b;color:#edf2f7;font:14px system-ui,sans-serif}
main{max-width:760px;margin:auto;padding:20px}.card{background:#1a2029;border:1px solid #303946;border-radius:10px;padding:16px;margin-bottom:14px}
h1,h2{margin-top:0}label{display:block;margin:8px 0;color:#c7d0dc}input[type=text],input[type=password]{width:100%;box-sizing:border-box;padding:9px;background:#11161d;color:#fff;border:1px solid #303946;border-radius:6px}
button{background:#236aa7;color:white;border:0;border-radius:6px;padding:9px 12px;cursor:pointer}.grid{display:grid;grid-template-columns:repeat(2,1fr);gap:8px}
.value{font-weight:bold;color:#56b4f5}small{color:#9ba7b6}@media(max-width:600px){.grid{grid-template-columns:1fr}}
</style></head><body><main>
<h1>ESPAtomosMqtt</h1>
<section class="card"><h2>Status ao vivo</h2><div class="grid">
<div>Modo<br><span id="mode" class="value">-</span></div>
<div>IP local<br><span id="ip" class="value">-</span></div>
<div>RSSI Wi-Fi<br><span id="rssi" class="value">-</span> dBm</div>
<div>Heap livre<br><span id="heap" class="value">-</span> bytes</div>
<div>Clientes TCP<br><span id="tcp" class="value">-</span></div>
<div>Clientes WS<br><span id="ws" class="value">-</span></div>
<div>Uptime<br><span id="uptime" class="value">-</span> segundos</div>
<div>Autenticacao<br><span id="auth" class="value">-</span></div>
<div>Usuario atual<br><span id="user" class="value">-</span></div>
<div>Endereco mDNS<br><span id="mdns" class="value">-</span></div>
</div></section>
<section class="card"><h2>Autenticacao MQTT</h2>
<label><input id="authEnabled" type="checkbox"> Exigir autenticacao (usuario/senha)</label>
<label>Usuario MQTT<input id="mqttUser" type="text" autocomplete="username"></label>
<label>Senha MQTT<input id="mqttPass" type="password" autocomplete="new-password"></label>
<small>A senha salva nunca e enviada ao painel. Se deixar em branco ao ativar, a senha atual sera mantida.</small><br><br>
<button id="save">Salvar e aplicar</button> <span id="result"></span>
</section>
<section class="card"><h2>Rede &amp; IP Estatico</h2>
<label><input id="staticIpEn" type="checkbox"> Usar IP estatico</label>
<label>IP estatico<input id="staticIp" type="text"></label>
<label>Gateway<input id="gateway" type="text"></label>
<label>Mascara<input id="subnet" type="text" value="255.255.255.0"></label>
<label>DNS<input id="dns1" type="text" value="192.168.15.1"></label>
<label>Nome mDNS (sem .local)<input id="mdnsHost" type="text" value="atomos-broker"></label>
<button id="saveNetwork">Salvar rede e reiniciar</button> <span id="networkResult"></span>
</section>
<section class="card"><h2>Acesso ao Painel Web (Admin)</h2>
<label><input id="webAuthEn" type="checkbox"> Proteger painel web com usuario e senha</label>
<label>Usuario Admin<input id="webUser" type="text" value="admin" autocomplete="username"></label>
<label>Senha Admin<input id="webPass" type="password" autocomplete="new-password"></label>
<small>Ao manter protegido, deixe a senha em branco para preservar a senha atual.</small><br><br>
<button id="saveWebAuth">Salvar acesso web</button> <span id="webAuthResult"></span>
</section></main>
<script>
const $=id=>document.getElementById(id);

async function status(){
  try{
    const r=await fetch('/api/status');
    const d=await r.json();
    $('mode').textContent=d.mode;
    $('ip').textContent=d.ip;
    $('rssi').textContent=d.rssi;
    $('heap').textContent=d.freeHeap;
    $('tcp').textContent=d.tcpClients;
    $('ws').textContent=d.wsClients;
    $('uptime').textContent=d.uptimeSec;
    $('auth').textContent=d.authEnabled?'Ativa':'Desativada';
    $('user').textContent=d.mqttUser||'-';
    $('mdns').textContent=d.mdns||'-';
    if(!$('authEnabled').dataset.loaded){
      $('authEnabled').checked=!!d.authEnabled;
      $('mqttUser').value=d.mqttUser||'';
      $('authEnabled').dataset.loaded='1';
    }
    if(!$('staticIpEn').dataset.loaded){
      $('staticIpEn').checked=!!d.staticIpEn;
      $('staticIp').value=d.staticIp||'';
      $('gateway').value=d.gateway||'';
      $('subnet').value=d.subnet||'';
      $('dns1').value=d.dns1||'';
      let mdnsHost=(d.mdns||'');
      if(mdnsHost.slice(0,7)==='http://') mdnsHost=mdnsHost.slice(7);
      if(mdnsHost.slice(-7)==='.local/') mdnsHost=mdnsHost.slice(0,-7);
      $('mdnsHost').value=mdnsHost||'atomos-broker';
      $('staticIpEn').dataset.loaded='1';
    }
    if(!$('webAuthEn').dataset.loaded){
      $('webAuthEn').checked=!!d.webAuthEn;
      $('webUser').value=d.webUser||'admin';
      $('webAuthEn').dataset.loaded='1';
    }
  }catch(e){
  }
}

$('save').onclick=async()=>{const body={authEnabled:$('authEnabled').checked,mqttUser:$('mqttUser').value,mqttPass:$('mqttPass').value};const r=await fetch('/api/config',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify(body)});const d=await r.json();$('result').textContent=d.ok?'Salvo.':'Erro: '+(d.error||'configuracao invalida');$('mqttPass').value='';status();};
$('saveNetwork').onclick=async()=>{const body={staticIpEn:$('staticIpEn').checked,staticIp:$('staticIp').value,gateway:$('gateway').value,subnet:$('subnet').value,dns1:$('dns1').value,mdnsHost:$('mdnsHost').value};const r=await fetch('/api/network',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify(body)});const d=await r.json();$('networkResult').textContent=d.ok?'Salvo. Reiniciando...':'Erro: '+(d.error||'configuracao invalida');};
$('saveWebAuth').onclick=async()=>{const body={webAuthEn:$('webAuthEn').checked,webUser:$('webUser').value,webPass:$('webPass').value};const r=await fetch('/api/webauth',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify(body)});const d=await r.json();$('webAuthResult').textContent=d.ok?'Salvo.':'Erro: '+(d.error||'configuracao invalida');$('webPass').value='';status();};

status();
setInterval(status,3000);
</script></body></html>
)rawliteral";

String jsonEscape(const String &value) {
  String out;
  out.reserve(value.length() + 8);
  for (size_t i = 0; i < value.length(); ++i) {
    char c = value.charAt(i);
    if (c == '"' || c == '\\') out += '\\';
    if (c == '\n') out += "\\n";
    else if (c == '\r') out += "\\r";
    else out += c;
  }
  return out;
}

String jsonStringValue(const String &json, const char *key) {
  String needle = String("\"") + key + "\"";
  int keyPos = json.indexOf(needle);
  if (keyPos < 0) return "";
  int colon = json.indexOf(':', keyPos + needle.length());
  if (colon < 0) return "";
  int quote = json.indexOf('"', colon + 1);
  if (quote < 0) return "";
  String out;
  for (int i = quote + 1; i < json.length(); ++i) {
    char c = json.charAt(i);
    if (c == '\\' && i + 1 < json.length()) {
      char next = json.charAt(++i);
      out += next == 'n' ? '\n' : next == 'r' ? '\r' : next;
    } else if (c == '"') break;
    else out += c;
  }
  return out;
}

bool jsonBoolValue(const String &json, const char *key) {
  String needle = String("\"") + key + "\"";
  int keyPos = json.indexOf(needle);
  if (keyPos < 0) return false;
  int colon = json.indexOf(':', keyPos + needle.length());
  if (colon < 0) return false;
  String tail = json.substring(colon + 1);
  tail.trim();
  return tail.startsWith("true");
}

bool validIp(const String &value) {
  IPAddress address;
  return value.length() && address.fromString(value.c_str());
}

bool requireWebAuth() {
  if (!webAuthEn || webPass.isEmpty()) return true;
  if (configServer.authenticate(webUser.c_str(), webPass.c_str())) return true;
  configServer.requestAuthentication(BASIC_AUTH, "ESPAtomosMqtt Admin",
                                     "Autenticacao necessaria");
  return false;
}

void handleStatus() {
  if (!requireWebAuth()) return;
  String mdnsAddress;
  if (networkMode == "STA") mdnsAddress = "http://" + mdnsHost + ".local/";

  String json = "{";
  json += "\"ip\":\"" + (networkMode == "STA" ? WiFi.localIP() : WiFi.softAPIP()).toString() + "\",";
  json += "\"rssi\":" + String(WiFi.RSSI()) + ",";
  json += "\"freeHeap\":" + String(ESP.getFreeHeap()) + ",";
  json += "\"uptimeSec\":" + String(millis() / 1000UL) + ",";
  json += "\"tcpClients\":" + String(mqttTcp.activeConnections()) + ",";
  json += "\"wsClients\":" + String(mqttWs.activeConnections()) + ",";
  json += "\"authEnabled\":" + String(authEnabled ? "true" : "false") + ",";
  json += "\"mqttUser\":\"" + jsonEscape(mqttUser) + "\",";
  json += "\"mode\":\"" + networkMode + "\",";
  json += "\"mdns\":\"" + jsonEscape(mdnsAddress) + "\",";
  json += "\"staticIpEn\":" + String(staticIpEn ? "true" : "false") + ",";
  json += "\"staticIp\":\"" + jsonEscape(staticIp) + "\",";
  json += "\"gateway\":\"" + jsonEscape(gateway) + "\",";
  json += "\"subnet\":\"" + jsonEscape(subnet) + "\",";
  json += "\"dns1\":\"" + jsonEscape(dns1) + "\",";
  json += "\"webAuthEn\":" + String(webAuthEn ? "true" : "false") + ",";
  json += "\"webUser\":\"" + jsonEscape(webUser) + "\"";
  json += "}";
  configServer.send(200, "application/json", json);
}

void handleConfig() {
  if (!requireWebAuth()) return;
  String body = configServer.arg("plain");
  bool jsonRequest = body.indexOf('{') >= 0;
  bool enabled;
  String user;
  String pass;

  if (jsonRequest) {
    enabled = jsonBoolValue(body, "authEnabled");
    user = jsonStringValue(body, "mqttUser");
    pass = jsonStringValue(body, "mqttPass");
  } else {
    enabled = configServer.hasArg("authEnabled") &&
              (configServer.arg("authEnabled") == "1" ||
               configServer.arg("authEnabled") == "true" ||
               configServer.arg("authEnabled") == "on");
    user = configServer.arg("mqttUser");
    pass = configServer.arg("mqttPass");
  }

  user.trim();
  if (enabled) {
    if (!user.length()) user = mqttUser;
    if (!user.length()) {
      configServer.send(400, "application/json", "{\"ok\":false,\"error\":\"usuario vazio\"}");
      return;
    }
    if (!pass.length()) pass = mqttPass;
    if (!pass.length()) {
      configServer.send(400, "application/json", "{\"ok\":false,\"error\":\"senha vazia\"}");
      return;
    }
    mqttUser = user;
    mqttPass = pass;
  } else {
    if (user.length()) mqttUser = user;
    if (pass.length()) mqttPass = pass;
  }

  authEnabled = enabled;
  preferences.begin("atomos-mqtt", false);
  preferences.putBool("authEnabled", authEnabled);
  preferences.putString("mqttUser", mqttUser);
  preferences.putString("mqttPass", mqttPass);
  preferences.end();
  if (authEnabled) mqttRouter.setCredentials(mqttUser.c_str(), mqttPass.c_str());
  else mqttRouter.setCredentials("", "");

  Serial.print("Painel/config MQTT: autenticacao ");
  Serial.println(authEnabled ? "ativa" : "desativada");
  configServer.send(200, "application/json",
                    String("{\"ok\":true,\"authEnabled\":") +
                    (authEnabled ? "true" : "false") + "}");
}

void handleNetwork() {
  if (!requireWebAuth()) return;
  String body = configServer.arg("plain");
  bool jsonRequest = body.indexOf('{') >= 0;
  bool enabled;
  String ipValue, gatewayValue, subnetValue, dnsValue, hostValue;

  if (jsonRequest) {
    enabled = jsonBoolValue(body, "staticIpEn");
    ipValue = jsonStringValue(body, "staticIp");
    gatewayValue = jsonStringValue(body, "gateway");
    subnetValue = jsonStringValue(body, "subnet");
    dnsValue = jsonStringValue(body, "dns1");
    hostValue = jsonStringValue(body, "mdnsHost");
  } else {
    enabled = configServer.hasArg("staticIpEn") &&
              (configServer.arg("staticIpEn") == "1" ||
               configServer.arg("staticIpEn") == "true" ||
               configServer.arg("staticIpEn") == "on");
    ipValue = configServer.arg("staticIp");
    gatewayValue = configServer.arg("gateway");
    subnetValue = configServer.arg("subnet");
    dnsValue = configServer.arg("dns1");
    hostValue = configServer.arg("mdnsHost");
  }

  ipValue.trim(); gatewayValue.trim(); subnetValue.trim(); dnsValue.trim(); hostValue.trim();
  if (hostValue.length() >= 6 && hostValue.substring(hostValue.length() - 6) == ".local")
    hostValue = hostValue.substring(0, hostValue.length() - 6);
  if (!hostValue.length()) hostValue = "atomos-broker";
  if (enabled && (!validIp(ipValue) || !validIp(gatewayValue) ||
                  !validIp(subnetValue) || !validIp(dnsValue))) {
    configServer.send(400, "application/json", "{\"ok\":false,\"error\":\"IP invalido\"}");
    return;
  }

  preferences.begin("atomos-mqtt", false);
  preferences.putBool("staticIpEn", enabled);
  preferences.putString("staticIp", ipValue);
  preferences.putString("gateway", gatewayValue);
  preferences.putString("subnet", subnetValue);
  preferences.putString("dns1", dnsValue);
  preferences.putString("mdnsHost", hostValue);
  preferences.end();

  Serial.println("Painel/config rede: configuracao salva, reiniciando");
  configServer.send(200, "application/json", "{\"ok\":true,\"rebooting\":true}");
  restartScheduled = true;
  restartAt = millis() + 800;
}

void handleWebAuth() {
  if (!requireWebAuth()) return;
  String body = configServer.arg("plain");
  bool jsonRequest = body.indexOf('{') >= 0;
  bool enabled;
  String user;
  String pass;

  if (jsonRequest) {
    enabled = jsonBoolValue(body, "webAuthEn");
    user = jsonStringValue(body, "webUser");
    pass = jsonStringValue(body, "webPass");
  } else {
    enabled = configServer.hasArg("webAuthEn") &&
              (configServer.arg("webAuthEn") == "1" ||
               configServer.arg("webAuthEn") == "true" ||
               configServer.arg("webAuthEn") == "on");
    user = configServer.arg("webUser");
    pass = configServer.arg("webPass");
  }

  user.trim();
  if (!user.length()) user = webUser;
  if (!user.length()) user = "admin";
  if (!pass.length()) pass = webPass;
  if (enabled && pass.isEmpty()) {
    configServer.send(400, "application/json",
                      "{\"ok\":false,\"error\":\"senha vazia\"}");
    return;
  }

  webAuthEn = enabled;
  webUser = user;
  webPass = pass;
  preferences.begin("atomos-mqtt", false);
  preferences.putBool("webAuthEn", webAuthEn);
  preferences.putString("webUser", webUser);
  preferences.putString("webPass", webPass);
  preferences.end();

  Serial.print("Painel/config web: autenticacao ");
  Serial.println(webAuthEn ? "ativa" : "desativada");
  configServer.send(200, "application/json",
                    String("{\"ok\":true,\"webAuthEn\":") +
                    (webAuthEn ? "true" : "false") + "}");
}

void handleBridge() {
  if (!requireWebAuth()) return;
  configServer.send(404, "application/json", "{\"ok\":false,\"error\":\"rota indisponivel\"}");
}

void setup() {
  Serial.begin(115200);

  preferences.begin("atomos-mqtt", true);
  authEnabled = preferences.getBool("authEnabled", false);
  mqttUser = preferences.getString("mqttUser", "");
  mqttPass = preferences.getString("mqttPass", "");
  staticIpEn = preferences.getBool("staticIpEn", false);
  staticIp = preferences.getString("staticIp", "");
  gateway = preferences.getString("gateway", "");
  subnet = preferences.getString("subnet", "255.255.255.0");
  dns1 = preferences.getString("dns1", "192.168.15.1");
  mdnsHost = preferences.getString("mdnsHost", "atomos-broker");
  webAuthEn = preferences.getBool("webAuthEn", false);
  webUser = preferences.getString("webUser", "admin");
  webPass = preferences.getString("webPass", "");
  preferences.end();

  if (authEnabled && mqttUser.length() && mqttPass.length())
    mqttRouter.setCredentials(mqttUser.c_str(), mqttPass.c_str());
  else {
    authEnabled = false;
    mqttRouter.setCredentials("", "");
  }

  WiFi.mode(WIFI_STA);
  if (staticIpEn && validIp(staticIp) && validIp(gateway) &&
      validIp(subnet) && validIp(dns1)) {
    IPAddress ip, gw, mask, dns;
    ip.fromString(staticIp.c_str());
    gw.fromString(gateway.c_str());
    mask.fromString(subnet.c_str());
    dns.fromString(dns1.c_str());
    WiFi.config(ip, gw, mask, dns);
  }

  if (strlen(WIFI_SSID)) WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  else WiFi.disconnect();

  Serial.print("Conectando ao Wi-Fi");
  uint32_t started = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - started < 15000) {
    delay(300);
    Serial.print('.');
  }
  Serial.println();

  if (WiFi.status() == WL_CONNECTED) {
    networkMode = "STA";
    if (MDNS.begin(mdnsHost.c_str())) {
      MDNS.addService("http", "tcp", 80);
      MDNS.addService("mqtt", "tcp", 1883);
    }
  } else {
    networkMode = "AP";
    WiFi.mode(WIFI_AP_STA);
    WiFi.softAP("ESPAtomosMqtt-Config");
  }

  mqttTcp.begin();
  mqttWs.begin();
  configServer.on("/", HTTP_GET, []() {
    if (!requireWebAuth()) return;
    configServer.send_P(200, "text/html", INDEX_PAGE);
  });
  configServer.on("/api/status", HTTP_GET, handleStatus);
  configServer.on("/api/config", HTTP_POST, handleConfig);
  configServer.on("/api/network", HTTP_POST, handleNetwork);
  configServer.on("/api/webauth", HTTP_POST, handleWebAuth);
  configServer.on("/api/bridge", HTTP_POST, handleBridge);
  configServer.begin();

  Serial.println("Broker MQTT unificado ativo:");
  Serial.println("  TCP       :1883");
  Serial.println("  WebSocket :9001/mqtt (subprotocolo mqtt)");
  Serial.println("Limites: 8 clientes TCP+WS em conjunto; ate 4 sessoes WS.");

  if (networkMode == "STA") {
    Serial.print("Painel Web: http://");
    Serial.print(WiFi.localIP());
    Serial.println("/");
    Serial.print("mDNS: http://");
    Serial.print(mdnsHost);
    Serial.println(".local/");
  } else {
    Serial.println("Modo AP ativo: rede ESPAtomosMqtt-Config | Painel: http://192.168.4.1/");
  }
}

void loop() {
  mqttTcp.loop();
  mqttWs.loop();
  configServer.handleClient();
  if (mqttRouter.takeAuthRejected())
    Serial.println("MQTT: conexao recusada por autenticacao");
  if (mqttRouter.takeWillPublished())
    Serial.println("MQTT: LWT publicado");
  if (mqttRouter.takeRetainedUpdated())
    Serial.println("MQTT: mensagem Retained atualizada/removida");
  if (restartScheduled && (long)(millis() - restartAt) >= 0) ESP.restart();
  delay(1);
}
