# KinopioHub.ino

用于 ESP32 Arduino 的 KinopioHub 风格 JSON 消息客户端，底层使用 NATS Core。

[English README](README.md)

## 功能

- 只面向 JSON 文本的发布/订阅、请求/响应、服务响应。
- 支持普通 NATS subject，也支持 Kinopio 风格的 `scope.variable` 辅助方法。
- 支持 TLS、明文 TCP、Token、用户名/密码、NKey 和 `.creds` 认证。
- 可选 ESP32 FreeRTOS 性能模式，将 NATS socket I/O 移出 Arduino loop。
- 核心协议热路径使用固定缓冲区，不依赖 `String` 分配。

## 环境要求

- 支持 Arduino framework 的 ESP32 开发板。
- TLS 连接使用 `WiFiClientSecure`，明文 TCP 使用 `WiFiClient`。
- PlatformIO 或 Arduino IDE。

本库目标平台是 ESP32，不支持其他 Arduino 平台。

## 安装

### PlatformIO

将本仓库作为库依赖：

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

将本仓库克隆或下载到 Arduino 的 `libraries` 目录，然后 include：

```cpp
#include <KinopioHub.h>
```

## 快速开始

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

完整 Wi-Fi 设置和串口状态输出见示例：

- `examples/BasicPubSub/BasicPubSub.ino`
- `examples/RequestReply/RequestReply.ino`
- `examples/JsInterop/JsInterop.ino`

## 公开 API

使用现有 Arduino client 创建 hub：

```cpp
WiFiClientSecure tlsClient;
KinopioHub hub(tlsClient);
```

连接生命周期：

```cpp
bool begin(const char* host, uint16_t port, const KinopioHubConfig& config);
void loop();
void stop();
bool connected() const;
KinopioError lastError() const;
const char* lastErrorMessage() const;
```

消息接口：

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

辅助形式会组合出 `scope.variable` subject。例如 `pub("chat", "messages", json)` 会发布到 `chat.messages`。

## 消息回调

回调收到的是库内部复制出的非拥有视图：

```cpp
void onMessage(const KinopioMessageView& message, void* userData) {
  Serial.write(message.subject, message.subjectLength);
  Serial.write(message.payload, message.payloadLength);
}
```

服务回调会收到一个 responder：

```cpp
void onRequest(const KinopioMessageView& message, KinopioResponder& responder, void* userData) {
  (void)message;
  (void)userData;
  responder.replyJson("{\"ok\":true}");
}
```

需要频繁调用 `hub.loop()`。兼容模式下，网络处理和回调派发都在 `loop()` 内完成。性能模式下，网络处理运行在 FreeRTOS 任务中，但用户回调仍然只会从 `hub.loop()` 派发。

## 配置

`KinopioHubConfig` 的默认值面向 ESP32 保守设置：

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

限制：

- subject 最大长度：128 字节。
- queue 最大长度：128 字节。
- payload 最大长度：1536 字节。
- 默认订阅/请求/服务槽位：8/4/4。

`validateJson` 只做轻量 JSON 文本形态校验，不等同于完整 JSON 解析器。

## TLS 和明文 TCP

默认使用 TLS 证书校验：

```cpp
WiFiClientSecure client;
client.setCACert(rootCaPem);

KinopioHubConfig config;
config.security = KinopioSecurity::TlsVerify;
hub.begin("nats.example.com", 4222, config);
```

开发时连接公开演示服务器可使用：

```cpp
config.security = KinopioSecurity::TlsInsecureNoVerify;
```

明文 TCP 需要使用 `WiFiClient`，不能使用 `WiFiClientSecure`：

```cpp
WiFiClient client;
KinopioHub hub(client);

KinopioHubConfig config;
config.security = KinopioSecurity::PlainTcp;
hub.begin("192.168.1.10", 4222, config);
```

`demo.nats.io:4443` 会先发送明文 `INFO`，然后 socket 再升级到 TLS。本库已在 ESP32 路径中处理这个流程。

## 认证

```cpp
config.auth = KinopioAuth::none();
config.auth = KinopioAuth::token("token-value");
config.auth = KinopioAuth::userPass("username", "password");
config.auth = KinopioAuth::nkey(nullptr, userSeed);
config.auth = KinopioAuth::creds(credsText);
```

NKey 认证中，第一个参数传 `nullptr` 时会从 user seed 推导 public key。不要提交凭据、seed、token、证书或生成的认证材料。

mTLS 使用方式是在构造或启动 hub 之前配置 `WiFiClientSecure` 的客户端证书和私钥。库在执行 ESP32 NATS TLS 升级时会复制这些 TLS 设置。

## 性能模式

性能模式会启动一个 FreeRTOS 任务处理 NATS socket I/O：

```cpp
KinopioHubConfig config;
config.performanceMode = true;
hub.begin("demo.nats.io", 4443, config);
```

用户回调仍然从 `hub.loop()` 执行。client 交给 `KinopioHub` 后，应用代码不要再直接访问同一个 socket。

默认 I/O task 栈大小是为 ESP32 TLS 握手保守设置的：

```cpp
config.ioTaskStackWords = 24576;
config.ioTaskPriority = 1;
config.ioTaskCore = -1;
config.ioTaskDelayMs = 1;
```

没有真实硬件测试前，不要缩小 task 栈。

## 构建示例

在仓库根目录运行：

```sh
pio ci --board=esp32dev --lib=. examples/BasicPubSub/BasicPubSub.ino
pio ci --board=esp32dev --lib=. examples/RequestReply/RequestReply.ino
pio ci --board=esp32dev --lib=. examples/JsInterop/JsInterop.ino
```

示例中 Wi-Fi 信息使用编译期占位：

```cpp
#define KINOPIO_WIFI_SSID "REPLACE_ME"
#define KINOPIO_WIFI_PASSWORD "REPLACE_ME"
```

请通过本地 build flags 设置，或只修改私有本地副本。不要提交真实 Wi-Fi 凭据。

## JavaScript 互操作检查

JS 互操作脚本位于 `test/`：

```sh
cd test
npm install
npm test
```

需要硬件的检查要求 ESP32 正在运行 `examples/JsInterop/JsInterop.ino`：

```sh
KINOPIO_REQUIRE_ESP32=1 npm test
npm run test:perf
```

认证校验使用 `test/auth-mock-server.mjs`，临时凭据和证书应放在仓库外。

## 许可证

GPL-3.0-or-later。见 `LICENSE`。
