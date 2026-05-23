# KinopioHub.ino

ESP32 Arduino client for KinopioHub-style JSON messaging over NATS Core.

[中文说明](README_zh-CN.md)

## Features

- JSON-only publish/subscribe, request/reply, and service responders.
- Works with normal NATS subjects and Kinopio-style `scope.variable` helpers.
- TLS, plain TCP, token auth, user/password auth, NKey auth, and `.creds` auth.
- Optional ESP32 FreeRTOS performance mode for moving NATS socket I/O off the Arduino loop.
- Fixed-size buffers on hot paths; no `String` allocation in the core protocol path.

## Requirements

- ESP32 board supported by the Arduino framework.
- `WiFiClientSecure` for TLS connections, or `WiFiClient` for plain TCP.
- PlatformIO or Arduino IDE.

This library targets ESP32. Other Arduino platforms are not supported.

## Installation

### PlatformIO

Use this repository as a library dependency:

```ini
[env:esp32dev]
platform = espressif32
board = esp32dev
framework = arduino
lib_deps =
  https://github.com/skybox/KinopioHub.ino.git
build_unflags = -std=gnu++11
build_flags =
  -std=gnu++17
```

### Arduino IDE

Clone or download this repository into your Arduino `libraries` directory, then include:

```cpp
#include <KinopioHub.h>
```

## Quick Start

```cpp
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <KinopioHub.h>

WiFiClientSecure client;
KinopioHub hub(client);

void onMessage(const KinopioMessageView& message, void* userData) {
  (void)userData;
  Serial.write(message.payload, message.payloadLength);
  Serial.println();
}

void setup() {
  Serial.begin(115200);
  WiFi.begin("REPLACE_ME", "REPLACE_ME");
  while (WiFi.status() != WL_CONNECTED) {
    delay(250);
  }

  KinopioHubConfig config;
  config.security = KinopioSecurity::TlsInsecureNoVerify;
  config.auth = KinopioAuth::none();

  if (!hub.begin("demo.nats.io", 4443, config)) {
    Serial.println(hub.lastErrorMessage());
    return;
  }

  hub.sub("chat", "messages", onMessage);
  hub.pub("chat", "messages", "{\"from\":\"esp32\",\"text\":\"hello\"}");
}

void loop() {
  hub.loop();
}
```

The examples provide complete Wi-Fi setup and status logging:

- `examples/BasicPubSub/BasicPubSub.ino`
- `examples/RequestReply/RequestReply.ino`
- `examples/JsInterop/JsInterop.ino`

## Public API

Create a hub from an existing Arduino client:

```cpp
WiFiClientSecure tlsClient;
KinopioHub hub(tlsClient);
```

Connection lifecycle:

```cpp
bool begin(const char* host, uint16_t port, const KinopioHubConfig& config);
void loop();
void stop();
bool connected() const;
KinopioError lastError() const;
const char* lastErrorMessage() const;
```

Messaging:

```cpp
hub.publishJson("chat.messages", "{\"ok\":true}");
hub.pub("chat", "messages", "{\"ok\":true}");

hub.subscribe("chat.messages", onMessage);
hub.sub("chat", "messages", onMessage);

hub.request("math.calculator", "{\"operation\":\"ping\"}", onReply);
hub.req("math", "calculator", "{\"operation\":\"ping\"}", onReply);

hub.serve("math.calculator", onRequest);
hub.serve("math", "calculator", onRequest);
```

The helper forms compose `scope.variable` subjects. For example, `pub("chat", "messages", json)` publishes to `chat.messages`.

## Message Callbacks

Callbacks receive a non-owning view into a message copied by the library:

```cpp
void onMessage(const KinopioMessageView& message, void* userData) {
  Serial.write(message.subject, message.subjectLength);
  Serial.write(message.payload, message.payloadLength);
}
```

Service callbacks receive a responder:

```cpp
void onRequest(const KinopioMessageView& message, KinopioResponder& responder, void* userData) {
  (void)message;
  (void)userData;
  responder.replyJson("{\"ok\":true}");
}
```

Call `hub.loop()` frequently. In compatibility mode it performs network work and callback dispatch. In performance mode, network work runs in a FreeRTOS task, but user callbacks are still dispatched only from `hub.loop()`.

## Configuration

`KinopioHubConfig` defaults are conservative for ESP32:

```cpp
KinopioHubConfig config;
config.security = KinopioSecurity::TlsVerify;
config.auth = KinopioAuth::none();
config.noEcho = false;
config.validateJson = true;
config.performanceMode = false;
config.connectTimeoutMs = 5000;
config.commandTimeoutMs = 3000;
config.pingIntervalMs = 3000;
config.reconnectDelayMs = 1000;
config.maxSubscriptions = 8;
config.maxRequests = 4;
config.maxServices = 4;
```

Limits:

- Maximum subject length: 128 bytes.
- Maximum queue length: 128 bytes.
- Maximum payload length: 1536 bytes.
- Default subscription/request/service slots: 8/4/4.

`validateJson` performs lightweight JSON text-shape validation. It does not replace a full JSON parser.

## TLS and Plain TCP

TLS verification is the default:

```cpp
WiFiClientSecure client;
client.setCACert(rootCaPem);

KinopioHubConfig config;
config.security = KinopioSecurity::TlsVerify;
hub.begin("nats.example.com", 4222, config);
```

For development against public demo servers:

```cpp
config.security = KinopioSecurity::TlsInsecureNoVerify;
```

For plain TCP, use `WiFiClient`, not `WiFiClientSecure`:

```cpp
WiFiClient client;
KinopioHub hub(client);

KinopioHubConfig config;
config.security = KinopioSecurity::PlainTcp;
hub.begin("192.168.1.10", 4222, config);
```

`demo.nats.io:4443` sends cleartext `INFO` before the socket upgrades to TLS. This library handles that ESP32 path internally.

## Authentication

```cpp
config.auth = KinopioAuth::none();
config.auth = KinopioAuth::token("token-value");
config.auth = KinopioAuth::userPass("username", "password");
config.auth = KinopioAuth::nkey(nullptr, userSeed);
config.auth = KinopioAuth::creds(credsText);
```

For NKey auth, the public key can be derived from the user seed by passing `nullptr` as the first argument. Do not commit credentials, seeds, tokens, certificates, or generated auth files.

For mTLS, configure the `WiFiClientSecure` client certificate and key before constructing or starting the hub. The library copies the TLS settings when it performs the ESP32 NATS TLS upgrade.

## Performance Mode

Performance mode starts a FreeRTOS task for NATS socket I/O:

```cpp
KinopioHubConfig config;
config.performanceMode = true;
hub.begin("demo.nats.io", 4443, config);
```

User callbacks still run from `hub.loop()`. Keep all direct socket access outside your application code after the client is owned by `KinopioHub`.

The default I/O task stack is intentionally large enough for ESP32 TLS handshakes:

```cpp
config.ioTaskStackWords = 24576;
config.ioTaskPriority = 1;
config.ioTaskCore = -1;
config.ioTaskDelayMs = 1;
```

Do not reduce the stack size without testing on real hardware.

## Building Examples

From the repository root:

```sh
pio ci --board=esp32dev --lib=. examples/BasicPubSub/BasicPubSub.ino
pio ci --board=esp32dev --lib=. examples/RequestReply/RequestReply.ino
pio ci --board=esp32dev --lib=. examples/JsInterop/JsInterop.ino
```

The examples use compile-time Wi-Fi placeholders:

```cpp
#define KINOPIO_WIFI_SSID "REPLACE_ME"
#define KINOPIO_WIFI_PASSWORD "REPLACE_ME"
```

Set them in your local build flags or edit a private local copy. Do not commit real Wi-Fi credentials.

## JavaScript Interop Checks

The JS interop scripts live in `test/`:

```sh
cd test
npm install
npm test
```

Hardware-required checks need an ESP32 running `examples/JsInterop/JsInterop.ino`:

```sh
KINOPIO_REQUIRE_ESP32=1 npm test
npm run test:perf
```

Auth validation uses `test/auth-mock-server.mjs` with temporary credentials and certificates outside the repository.

## License

GPL-3.0-or-later. See `LICENSE`.
