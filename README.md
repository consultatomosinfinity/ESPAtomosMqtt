# ESPAtomosMqtt — Fase 2: broker MQTT unificado TCP + WebSocket

Biblioteca Arduino-ESP32 com um roteador MQTT em RAM compartilhado por conexões TCP e WebSocket. Os listeners não criam socket entre si: o transporte entrega bytes MQTT diretamente ao parser/roteador comum.

## Resultado da Fase 2

- `MqttRouter`: slots fixos para **8 clientes no total** (TCP + WebSocket) e até **32 inscrições** compartilhadas.
- `MqttTcpServer`: listener MQTT TCP em `:1883`.
- `MqttWsServer`: até **4 clientes WebSocket simultâneos** em `:9001/mqtt`, negociando o subprotocolo `mqtt`.
- Pacotes implementados: CONNECT/CONNACK, SUBSCRIBE/SUBACK, PUBLISH QoS 0, UNSUBSCRIBE/UNSUBACK, PINGREQ/PINGRESP e DISCONNECT.
- Filtros `+` e `#`, com regra de não casar tópicos `$...` por filtros wildcard iniciados sem `$`.
- Uma única entrega a cada cliente mesmo que mais de uma inscrição sua case com o tópico.

Limites fixos atuais: pacote MQTT completo de 512 bytes, tópico/filtro de até 95 bytes, Client ID de até 39 bytes, 32 inscrições e 8 conexões em operação somando os transportes. SUBACK concede QoS 0. O broker não implementa entrega QoS 1/2, mensagens retained, sessões offline persistentes, Last Will, autenticação, ACL, TLS/WSS, validação completa de UTF-8 ou timers de keepalive. Um PUBLISH de entrada com QoS maior que 0 é recusado fechando a conexão; CONNECT que peça sessão persistente ou Will é recusado com CONNACK `0x03`, e flags de autenticação com CONNACK `0x05`.

O roteador reserva por declaração 4.096 bytes de RX MQTT (`8 × 512`), 3.072 bytes de filtros (`32 × 96`) e 320 bytes de Client IDs (`8 × 40`), além de ponteiros, flags e metadados. As três matrizes nomeadas somam 7.488 bytes (aproximadamente 7,3 KiB); isso não inclui os metadados, estruturas de sockets, heap interno do Wi-Fi, objetos dos transports nem stack temporária. O handshake WS usa um buffer local de 2.048 bytes; parsing e envio usam buffers temporários de até 512 bytes. São valores derivados das dimensões declaradas, não medição de heap/stack no hardware.

## Compatibilidade hardware validada

O usuário validou a Fase 1 no hardware real **DOIT ESP32 DEVKIT V1, Arduino-ESP32 3.3.12**, com AtomosHome/MQTT.js em `ws://192.168.15.4:9001/mqtt`. Estes três ajustes foram mantidos na Fase 2:

1. `MqttWsServer::hasClient()` não é `const`.
2. Handshake usa `mbedtls_sha1(...)`, sem sufixo `_ret`, compatível com mbedTLS 3.x no core 3.3.12.
3. Buffer HTTP de handshake é de 2048 bytes; a sessão aplica `client.setNoDelay(true)`; `writeAll()` repete escritas parciais até concluir ou expirar.

A Fase 2 em si ainda precisa ser compilada e testada no hardware da instalação final.

## Arquitetura

```text
WiFiServer :1883 ── bytes MQTT TCP ──┐
                                     ├── MqttRouter (slots/inscrições em RAM)
WiFiServer :9001 ── RFC6455 ─────────┘       ├─ parser por cliente e buffer RX fixo
  GET /mqtt, subprotocolo mqtt                ├─ tabela de inscrições (+/#)
  remove máscara/framing WS                    └─ fan-out PUBLISH QoS 0
```

`MqttRouter` recebe um `PacketSink` por conexão, atribui um slot e expõe `feed(slot, bytes, length)`. `MqttTcpServer` alimenta esses bytes diretamente a partir do socket TCP. `MqttWsServer` valida o frame binário, remove a máscara do cliente e usa o mesmo `feed()`. Na saída, o roteador chama o `PacketSink` daquela sessão, que escreve no TCP ou encapsula o pacote MQTT em um frame binário WS. Não existe `WiFiClient.connect()` interno nem loopback.

No sketch de exemplo, os dois listeners recebem referência explícita ao mesmo `MqttRouter`. Os construtores de compatibilidade sem roteador explícito também usam `defaultMqttRouter()`, mas a injeção explícita é a forma recomendada.

As chamadas `loop()` dos dois listeners são sequenciais no loop Arduino; por isso o roteador não usa mutex. Se os transports forem migrados para tasks FreeRTOS diferentes, será necessário serializar o acesso ao roteador e às sessões.

## Instalação e exemplo

Copie o projeto para `Documents/Arduino/libraries/ESPAtomosMqtt`, abra `examples/UnifiedBroker/UnifiedBroker.ino`, preencha `WIFI_SSID` e `WIFI_PASSWORD` e compile para a placa ESP32.

As classes públicas estão no namespace `ESPAtomosMqtt`.

Depois do boot, o Serial informa o endereço IP e os listeners. O painel web pode se conectar e assinar o tópico solicitado:

```js
const client = mqtt.connect('ws://192.168.15.4:9001/mqtt', {
  protocolVersion: 4,
  clean: true,
  clientId: `atomoshome-${Math.random().toString(16).slice(2)}`
});

client.on('connect', () => {
  client.subscribe('casa/sala/cabine/state', { qos: 0 });
});
client.on('message', (topic, payload) => {
  console.log(topic, payload.toString());
});
```

Para validar o tráfego cruzado entre transports, conecte um publicador MQTT TCP à porta `1883` e publique no tópico `casa/sala/cabine/state` com QoS 0. Um segundo cliente WebSocket ou TCP que assinou esse tópico deve receber o PUBLISH. O caminho inverso (publicar por WebSocket e receber por TCP) passa pela mesma tabela.

Exemplo mínimo com MQTT.js em Node para publicar por TCP:

```js
const mqtt = require('mqtt');
const tcp = mqtt.connect('mqtt://192.168.15.4:1883', {
  protocolVersion: 4,
  clean: true,
  clientId: `tcp-pub-${Math.random().toString(16).slice(2)}`
});
tcp.on('connect', () => {
  tcp.publish('casa/sala/cabine/state', JSON.stringify({ online: true }), { qos: 0 });
});
```

No AtomosHome, use `ws://<IP_DO_ESP32>:9001/mqtt`, `protocolVersion: 4`, `clean: true`, e faça `subscribe`/`publish` com QoS 0. A porta TCP 1883 é para clientes MQTT TCP, não para a API WebSocket do navegador.

## Decisões de protocolo e operação

- CONNECT responde CONNACK `20 02 00 00`. IDs vazios são atribuídos como `anon-N` quando Clean Session está ligado; IDs ativos duplicados fecham a conexão anterior.
- SUBSCRIBE valida filtros, instala/atualiza inscrições e devolve um SUBACK para cada filtro, concedendo QoS 0. Filtro inválido ou tabela cheia recebe `0x80` para aquela inscrição.
- `+` casa um nível; `#` deve ser o último nível e casa zero ou mais níveis (por exemplo, `casa/sala/cabine/#` também casa `casa/sala/cabine`).
- O fan-out PUBLISH ignora o bit RETAIN de entrada porque ainda não existe armazenamento retained. Não há persistência de sessão depois de desconectar.
- `DISCONNECT` e fechamento do transporte removem as inscrições da conexão. TCP aceita fluxo MQTT parcial/coalescido; WebSocket aceita somente frames binários finais, não fragmentados, com payload limitado ao buffer MQTT.
- A capacidade comum permanece 8 clientes mesmo que cada listener tenha seu próprio array de sockets. Sem slot no roteador, a nova conexão é fechada. O servidor WS possui quatro sessões locais; TCP possui oito.

## Testes automatizados portáveis

Executar do diretório da biblioteca:

```bash
g++ -std=c++11 -Wall -Wextra -Werror -Isrc \
  src/MqttRouter.cpp tests/test_router.cpp -o /tmp/test-router
/tmp/test-router

g++ -std=c++11 -Wall -Wextra -Werror -Isrc \
  src/MqttMiniCore.cpp tests/test_core.cpp -o /tmp/test-core
/tmp/test-core
```

`test_router.cpp` verifica CONNECT/CONNACK, SUBSCRIBE/SUBACK, casamento `+`/`#`, PUBLISH QoS 0, deduplicação para múltiplas inscrições do mesmo cliente, UNSUBSCRIBE/UNSUBACK, PINGREQ/PINGRESP, DISCONNECT, limite de clientes e Remaining Length multibyte de SUBACK. `test_core.cpp` mantém a regressão da PoC da Fase 1.

## Arquivos

```text
src/MqttTransport.h       contrato PacketSink por conexão
src/MqttRouter.h/.cpp     parser, slots e roteador compartilhado em RAM
src/MqttTcpServer.h/.cpp  transporte TCP :1883
src/MqttWsServer.h/.cpp   transporte RFC 6455 :9001/mqtt
src/MqttMiniCore.h/.cpp   core mínimo legado da Fase 1, mantido para compatibilidade
examples/UnifiedBroker/UnifiedBroker.ino
examples/ConnectPoc/ConnectPoc.ino
tests/test_router.cpp
tests/test_core.cpp
```

## Referências

- [MQTT 3.1.1 — OASIS](https://docs.oasis-open.org/mqtt/mqtt/v3.1.1/mqtt-v3.1.1.html)
- [MQTT.js — documentação do cliente](https://github.com/mqttjs/MQTT.js)
- [Arduino-ESP32 3.3.12 NetworkServer API](https://github.com/espressif/arduino-esp32/blob/3.3.12/libraries/Network/src/NetworkServer.h) — `accept()` e limite de clientes do listener.
- [ESP-IDF HTTP Server/WebSocket](https://docs.espressif.com/projects/esp-idf/en/stable/esp32/api-reference/protocols/esp_http_server.html) — alternativa recomendada caso o transport WS seja migrado para ESP-IDF nativo.
