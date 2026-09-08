#include <WiFi.h>
#include <time.h>
#include <sys/time.h>
#include <KinopioHub.h>
#include <core/Protocol.h>
#include <KinopioTestConfig.h>

kinopio::Hub* hub = nullptr;
String input;

void resources(JsonObject result) {
  result["freeHeap"] = ESP.getFreeHeap();
  result["minFreeHeap"] = ESP.getMinFreeHeap();
  result["maxAllocHeap"] = ESP.getMaxAllocHeap();
  result["sketchSize"] = ESP.getSketchSize();
  result["freeSketchSpace"] = ESP.getFreeSketchSpace();
}

void reply(JsonDocument& request) {
  JsonDocument response;
  response["id"] = request["id"];
  const String op = request["op"] | "";
  if (op == "configure") {
    if (hub) { hub->close(); delete hub; }
    hub = new kinopio::Hub();
    kinopio::Config config;
    config.namespaceName = request["namespace"] | "arduino-test";
    config.name = "esp32-acceptance";
    config.server = request["server"] | "";
    config.token = request["token"] | "";
    config.user = request["user"] | "";
    config.password = request["password"] | "";
    config.caCertificate = request["caCertificate"] | "";
    config.tlsFirst = request["tlsFirst"] | true;
    config.group = request["group"] | "default";
    config.maxMemoryBytes = request["maxMemoryBytes"] | config.maxMemoryBytes;
    config.maxVariables = request["maxVariables"] | config.maxVariables;
    config.maxValueBytes = request["maxValueBytes"] | config.maxValueBytes;
    config.maxMessageBytes = request["maxMessageBytes"] | config.maxMessageBytes;
    config.maxInstances = request["maxInstances"] | config.maxInstances;
    if (!hub->begin(config)) response["error"] = hub->lastError();
    else response["result"] = true;
  } else if (op == "handles") {
    kinopio::Config config;
    config.server = "nats://127.0.0.1:4222";
    auto temporary = new kinopio::Hub();
    temporary->begin(config);
    temporary->disconnect();
    auto scope = temporary->scope("test");
    auto variable = scope.var("lifetime");
    response["result"]["initialSet"] = variable.set(1);
    delete temporary;
    response["result"]["expiredExists"] = variable.exists();
    response["result"]["expiredSet"] = variable.set(2);
    response["result"]["expiredScopeSet"] = scope.var("later").set(3);
    kinopio::Hub callbackHub;
    callbackHub.begin(config);
    callbackHub.disconnect();
    auto watched = callbackHub.scope("test").var("callback");
    bool invoked = false;
    watched.watch([&](const kinopio::Variable& value) {
      if (value.exists()) { invoked = true; callbackHub.close(); }
    });
    watched.set(1);
    response["result"]["callbackInvoked"] = invoked;
    response["result"]["callbackClosed"] = callbackHub.status()["connection"] == "closed";
  } else if (op == "clock") {
    if (request["unixTime"].is<int64_t>()) {
      timeval now = {};
      now.tv_sec = request["unixTime"].as<int64_t>();
      settimeofday(&now, nullptr);
    }
    if (request["start"] | false) {
      const char* server = request["server"] | "pool.ntp.org";
      configTime(0, 0, server);
    }
    response["result"]["unixTime"] = static_cast<int64_t>(time(nullptr));
    response["result"]["ready"] = time(nullptr) >= 1700000000;
  } else if (op == "wifiDisconnect") {
    WiFi.setAutoReconnect(false);
    response["result"] = WiFi.disconnect(false, false);
  } else if (op == "wifiReconnect") {
    WiFi.setAutoReconnect(true);
    response["result"] = WiFi.reconnect();
  } else if (op == "wifi") {
    response["result"]["connected"] = WiFi.status() == WL_CONNECTED;
    response["result"]["address"] = WiFi.localIP().toString();
    resources(response["result"]["resources"].to<JsonObject>());
  } else if (op == "reboot") {
    response["result"] = true;
    Serial.println(kinopio::protocol::json(response.as<JsonVariantConst>()).c_str()); Serial.flush();
    ESP.restart(); return;
  } else if (!hub) {
    response["error"] = "Configure the SDK first";
  } else {
    auto variable = hub->scope(request["scope"] | "devices").var(request["name"] | "battery");
    if (op == "get") {
      auto result = response["result"].to<JsonObject>();
      result["value"] = variable.value();
      result["exists"] = variable.exists();
      result["pending"] = variable.pending();
      auto version = result["version"].to<JsonObject>();
      version["counter"] = variable.versionCounter();
      version["writer"] = variable.versionWriter();
    } else if (op == "set") {
      response["result"] = variable.set(request["value"].as<JsonVariantConst>());
    } else if (op == "delete" || op == "erase") {
      response["result"] = variable.erase();
    } else if (op == "flush") {
      if (!hub->flush(request["timeoutMs"] | 5000U)) response["error"] = "NATS flush failed: " + hub->lastError();
      else response["result"] = true;
    } else if (op == "status") {
      response["result"] = hub->status();
      resources(response["result"]["resources"].to<JsonObject>());
    } else if (op == "instances") {
      response["result"] = hub->instances();
    } else if (op == "disconnect") {
      hub->disconnect(); response["result"] = true;
    } else if (op == "reconnect") {
      hub->reconnect(); response["result"] = true;
    } else {
      response["error"] = "Unknown operation";
    }
  }
  Serial.println(kinopio::protocol::json(response.as<JsonVariantConst>()).c_str());
}

void setup() {
  Serial.begin(115200);
  WiFi.begin(KINOPIO_WIFI_SSID, KINOPIO_WIFI_PASSWORD);
}

void loop() {
  if (hub) hub->loop();
  while (Serial.available()) {
    const char c = Serial.read();
    if (c == '\n') {
      JsonDocument request;
      if (kinopio::protocol::parse(request, input.c_str())) reply(request);
      input = "";
    } else if (input.length() < 16384) {
      input += c;
    } else {
      input = "";
    }
  }
  delay(1);
}
