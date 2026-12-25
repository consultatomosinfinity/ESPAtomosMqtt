<div align="center">

<img src="docs/assets/banner.png" alt="ESPAtomosMqtt">

# ESPAtomosMqtt

### Broker MQTT leve para ESP32, com TCP, WebSocket e gerenciamento local

[![ESP32](https://img.shields.io/badge/ESP32-compatible-E7352C?logo=espressif&logoColor=white)](https://www.espressif.com/)
[![Arduino-ESP32 3.x](https://img.shields.io/badge/Arduino--ESP32-3.x-00979D)](https://github.com/espressif/arduino-esp32)
[![MQTT 3.1.1](https://img.shields.io/badge/MQTT-3.1.1-660066)](https://mqtt.org/)
[![TCP :1883](https://img.shields.io/badge/TCP-:1883-blue)](#especificações-e-limites)
[![WebSocket :9001/mqtt](https://img.shields.io/badge/WebSocket-:9001%2Fmqtt-8A2BE2)](#especificações-e-limites)
[![Zero Heap in src/](https://img.shields.io/badge/Zero%20Heap%20in-src%2F-success)](#por-que-usar-o-espatomosmqtt)

[Arquitetura](#arquitetura-e-fluxo-em-tempo-real) • [Aplicação Industrial](#caso-de-uso-industrial-cabine--subestação) • [Painel Web](#instalação-painel-web-e-uso-rápido) • [Especificações](#especificações-e-limites) • [Instalação](#instalação-painel-web-e-uso-rápido) • [Testes](#testes-automatizados-e-estrutura)

</div>

## Por que usar o ESPAtomosMqtt?

- **Broker local:** sem servidor MQTT externo para o fluxo básico.
- **Roteador compartilhado:** TCP e WebSocket usam o mesmo `MqttRouter`, sem loopback TCP.
- **Memória previsível:** estruturas e buffers fixos em RAM e **zero alocação dinâmica em `src/`**.
- **Hardware validado:** cerca de **200 KiB de heap livre** observados em DOIT ESP32 DEVKIT V1.
- **Gerenciamento integrado:** painel web nativo em `:80`, mDNS, IP estático e fallback AP.
- **Acesso seguro opcional:** proteção HTTP Basic do painel administrativo.
- **Rede resiliente:** fallback automático para `ESPAtomosMqtt-Config` quando o STA não conecta.
- **Módulo pronto:** mDNS padrão em `http://atomos-broker.local/`.

## Arquitetura e Fluxo em Tempo Real

<div align="center">

<img src="docs/assets/arquitetura-animada.svg" alt="Fluxo MQTT animado de Publish e Subscribe" width="100%">

</div>

O fluxo foi projetado para transportar pacotes MQTT diretamente aos listeners e ao roteador compartilhado, sem criar sockets TCP artificiais entre componentes:

| Rede ilustrada | Papel no broker |
|---|---|
| <img src="docs/assets/rede-mqtt.jpg" alt="Rede MQTT com ESP32, ESP8266 e dashboard" width="520"> | Clientes TCP em `:1883` e navegadores/WebSockets em `:9001/mqtt` compartilham o mesmo `MqttRouter`. O painel de configuração opera em `:80` e usa `WebServer`, `Preferences`/NVS e `ESPmDNS`. |

### Fluxo resumido

```text
Clientes TCP (:1883) ──> MqttTcpServer ──┐
                                         ├──> MqttRouter (8 slots / 32 inscrições)
Navegadores/WS (:9001/mqtt) -> MqttWsServer ─┘

Painel (:80) -> WebServer -> Preferences (NVS) + ESPmDNS
```

## Caso de Uso Industrial (Cabine / Subestação)

<div align="center">

<img src="docs/assets/cabine-iot.jpg" alt="Cabine elétrica com ESP32 e monitoramento MQTT" width="100%">

</div>

Em uma cabine primária, o ESP32 pode ler estado de disjuntor/contator e publicar mudanças no broker. Um dashboard ou app móvel acompanha os estados por `SUBSCRIBE` em WebSocket e pode enviar comandos de rearme; um equipamento ou monitor de planta pode usar TCP em `:1883` para integração local.

## Especificações e Limites

| Item | Valor |
|---|---|
| Protocolo | MQTT 3.1.1 |
| Capacidade | 8 clientes totais; 4 clientes WS simultâneos; 32 inscrições |
| Pacote máximo | 512 bytes |
| Tópico/filtro máximo | 95 bytes |
| Client ID máximo | 39 bytes |
| QoS | 0; o broker concede QoS 0 em SUBACK e encerra PUBLISH com QoS maior que 0 |
| Autenticação MQTT | Usuário/senha opcional |
| Last Will (LWT) | Topic/payload/retain suportados conforme implementação do roteador |
| Retained | Suporte fixo em RAM |
| Painel Web | `:80`, HTTP Basic administrativo opcional |
| Rede | mDNS, IP estático, fallback AP |
| Heap livre observado | ~203 KiB no DOIT ESP32 DEVKIT V1 |

## Instalação, Painel Web e Uso Rápido

### 1. Instale a biblioteca

Copie ou coloque a pasta `ESPAtomosMqtt` em `Documents/Arduino/libraries/ESPAtomosMqtt`, abra `examples/UnifiedBroker/UnifiedBroker.ino` no Arduino IDE e selecione uma placa ESP32.

### 2. Grave o firmware

Antes de compilar, mantenha no código-fonte:

```cpp
const char *WIFI_SSID = "";
const char *WIFI_PASSWORD = "";
```

Não coloque credenciais reais no repositório nem em commits. O projeto mantém o hook `pre-commit` como proteção adicional para impedir o envio de senhas reais.

Após o boot:

- Em modo STA, acesse o IP informado no Serial ou `http://atomos-broker.local/`.
- Em fallback AP, conecte-se a `ESPAtomosMqtt-Config` e acesse `http://192.168.4.1/`.
- O painel usa a porta `:80` e permite configurar rede, MQTT e autenticação administrativa.

### 3. Conexões mínimas

#### MQTT.js sobre WebSocket

```js
const mqtt = require("mqtt");

const client = mqtt.connect("ws://192.168.15.4:9001/mqtt", {
  clientId: "dashboard",
  protocolVersion: 4
});

client.on("connect", () => {
  client.subscribe("casa/sala/cabine/#", { qos: 0 });
  client.publish("casa/sala/cabine/state", "online", { qos: 0 });
});
```

No navegador, use o arquivo `tests/web-tester.html` e a URL padrão do WebSocket.

#### Node.js sobre TCP

Exemplo com o pacote `mqtt`:

```js
const mqtt = require("mqtt");

const client = mqtt.connect("mqtt://192.168.15.4:1883", {
  clientId: "tcp-monitor",
  protocolVersion: 4
});

client.on("connect", () => {
  client.subscribe("casa/sala/cabine/#", { qos: 0 });
});
```

## Testes Automatizados e Estrutura

Os testes de host podem ser compilados com `g++`:

```bash
g++ -std=c++11 -Isrc src/MqttRouter.cpp tests/test_router.cpp -o test-router
./test-router

g++ -std=c++11 -Isrc src/MqttMiniCore.cpp tests/test_core.cpp -o test-core
./test-core
```

Estrutura resumida:

```text
src/                 implementação da biblioteca
examples/
  UnifiedBroker/
  ConnectPoc/
tests/
  test_router.cpp
  test_core.cpp
  web-tester.html
docs/
  assets/
README.md
library.properties
```
