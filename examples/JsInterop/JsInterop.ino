#include <WiFi.h>
#include <WiFiClientSecure.h>

#include <KinopioHub.h>

namespace {

#ifndef KINOPIO_WIFI_SSID
#define KINOPIO_WIFI_SSID "REPLACE_ME"
#endif

#ifndef KINOPIO_WIFI_PASSWORD
#define KINOPIO_WIFI_PASSWORD "REPLACE_ME"
#endif

#ifndef KINOPIO_PERFORMANCE_MODE
#define KINOPIO_PERFORMANCE_MODE 0
#endif

constexpr const char* WIFI_SSID = KINOPIO_WIFI_SSID;
constexpr const char* WIFI_PASSWORD = KINOPIO_WIFI_PASSWORD;
constexpr uint32_t WIFI_TIMEOUT_MS = 20000;
constexpr uint32_t READY_PUBLISH_INTERVAL_MS = 5000;
constexpr uint32_t SELFTEST_REQUEST_INTERVAL_MS = 3000;
constexpr uint32_t SELFTEST_REQUEST_TIMEOUT_MS = 4000;

WiFiClientSecure gClient;
KinopioHub gHub(gClient);
KinopioHubConfig gConfig;
bool gJsSelftestConfirmed = false;
bool gJsSelftestPending = false;
uint32_t gLastReadyPublishMs = 0;
uint32_t gLastSelftestRequestMs = 0;
uint32_t gJsSelftestPendingSinceMs = 0;

const char* wifiStatusName(wl_status_t status) {
  switch (status) {
    case WL_IDLE_STATUS:
      return "IDLE";
    case WL_NO_SSID_AVAIL:
      return "NO_SSID";
    case WL_SCAN_COMPLETED:
      return "SCAN_DONE";
    case WL_CONNECTED:
      return "CONNECTED";
    case WL_CONNECT_FAILED:
      return "CONNECT_FAILED";
    case WL_CONNECTION_LOST:
      return "CONNECTION_LOST";
    case WL_DISCONNECTED:
      return "DISCONNECTED";
    default:
      return "UNKNOWN";
  }
}

void onInteropMessage(const KinopioMessageView& message, void* userData) {
  (void)userData;
  Serial.print("js->esp32 ");
  Serial.write(message.payload, message.payloadLength);
  Serial.println();

  if (!gHub.pub("interop", "esp32_to_js", "{\"from\":\"esp32\",\"pubAck\":true}")) {
    Serial.print("PUB FAIL ");
    Serial.println(gHub.lastErrorMessage());
  }
}

void onInteropRequest(const KinopioMessageView& message, KinopioResponder& responder, void* userData) {
  (void)message;
  (void)userData;
  responder.replyJson("{\"transport\":\"tcp+tls\",\"from\":\"esp32\"}");
}

void onJsSelftestReply(const KinopioMessageView& message, void* userData) {
  (void)userData;
  gJsSelftestPending = false;
  gJsSelftestConfirmed = true;
  Serial.print("esp32<-js ");
  Serial.write(message.payload, message.payloadLength);
  Serial.println();

  if (!gHub.pub("interop", "esp32_to_js", "{\"from\":\"esp32\",\"jsSelftestOk\":true}")) {
    Serial.print("PUB FAIL ");
    Serial.println(gHub.lastErrorMessage());
    return;
  }
  Serial.println("PUB PASS JS_SELFTEST");
}

void publishReadyHeartbeat() {
  const char* payload = gJsSelftestConfirmed
                            ? "{\"from\":\"esp32\",\"ready\":true,\"jsSelftestOk\":true}"
                            : "{\"from\":\"esp32\",\"ready\":true}";
  if (!gHub.pub("interop", "esp32_to_js", payload)) {
    Serial.print("PUB FAIL ");
    Serial.println(gHub.lastErrorMessage());
    return;
  }
  Serial.println("PUB PASS READY");
}

bool connectWifi() {
  Serial.println("WIFI CONNECT");
  WiFi.mode(WIFI_STA);
  WiFi.disconnect(true, true);
  delay(1000);

  int bestIndex = -1;
  int bestRssi = -999;
  const int count = WiFi.scanNetworks();
  for (int index = 0; index < count; ++index) {
    if (WiFi.SSID(index) != WIFI_SSID) {
      continue;
    }
    if (WiFi.RSSI(index) > bestRssi) {
      bestRssi = WiFi.RSSI(index);
      bestIndex = index;
    }
  }

  if (bestIndex >= 0) {
    Serial.print("WIFI TARGET rssi=");
    Serial.print(WiFi.RSSI(bestIndex));
    Serial.print(" ch=");
    Serial.println(WiFi.channel(bestIndex));
    WiFi.begin(WIFI_SSID, WIFI_PASSWORD, WiFi.channel(bestIndex), WiFi.BSSID(bestIndex), true);
  } else {
    WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  }
  const uint32_t startedAt = millis();
  wl_status_t status = WiFi.status();
  while (status != WL_CONNECTED && static_cast<uint32_t>(millis() - startedAt) < WIFI_TIMEOUT_MS) {
    delay(500);
    Serial.print(".");
    status = WiFi.status();
  }
  Serial.println();
  if (status != WL_CONNECTED) {
    Serial.print("WIFI FAIL status=");
    Serial.print(wifiStatusName(status));
    Serial.print(" code=");
    Serial.println(static_cast<int>(status));
    return false;
  }
  Serial.print("WIFI PASS ip=");
  Serial.println(WiFi.localIP());
  return true;
}

}  // namespace

void setup() {
  Serial.begin(115200);
  if (!connectWifi()) {
    return;
  }

  gConfig.security = KinopioSecurity::TlsInsecureNoVerify;
  gConfig.auth = KinopioAuth::none();
  gConfig.performanceMode = KINOPIO_PERFORMANCE_MODE != 0;

  Serial.print("MODE ");
  Serial.println(gConfig.performanceMode ? "PERFORMANCE" : "COMPAT");

  if (!gHub.begin("demo.nats.io", 4443, gConfig)) {
    Serial.print("BEGIN WAIT ");
    Serial.println(gHub.lastErrorMessage());
  } else {
    Serial.println("BEGIN PASS");
  }

  if (!gHub.sub("interop", "js_to_esp32", onInteropMessage)) {
    Serial.print("SUB FAIL ");
    Serial.println(gHub.lastErrorMessage());
  } else {
    Serial.println("SUB PASS");
  }

  if (!gHub.serve("interop", "esp32_service", onInteropRequest)) {
    Serial.print("SERVE FAIL ");
    Serial.println(gHub.lastErrorMessage());
  } else {
    Serial.println("SERVE PASS");
  }

  if (!gHub.pub("interop", "esp32_to_js", "{\"from\":\"esp32\",\"ready\":true}")) {
    Serial.print("PUB FAIL ");
    Serial.println(gHub.lastErrorMessage());
  } else {
    Serial.println("PUB PASS");
    gLastReadyPublishMs = millis();
  }
}

void loop() {
  gHub.loop();

  if (!gHub.connected()) {
    return;
  }

  const uint32_t now = millis();
  if (static_cast<uint32_t>(now - gLastReadyPublishMs) >= READY_PUBLISH_INTERVAL_MS) {
    publishReadyHeartbeat();
    gLastReadyPublishMs = now;
  }

  if (gJsSelftestPending &&
      static_cast<uint32_t>(now - gJsSelftestPendingSinceMs) > (SELFTEST_REQUEST_TIMEOUT_MS + 1000)) {
    gJsSelftestPending = false;
  }

  if (!gJsSelftestConfirmed && !gJsSelftestPending &&
      static_cast<uint32_t>(now - gLastSelftestRequestMs) >= SELFTEST_REQUEST_INTERVAL_MS) {
    if (!gHub.req("interop", "js_selftest", "{\"from\":\"esp32\",\"type\":\"selftest\"}", onJsSelftestReply,
                  nullptr, SELFTEST_REQUEST_TIMEOUT_MS)) {
      Serial.print("REQ FAIL ");
      Serial.println(gHub.lastErrorMessage());
    } else {
      Serial.println("REQ PASS JS_SELFTEST");
      gJsSelftestPending = true;
      gJsSelftestPendingSinceMs = now;
    }
    gLastSelftestRequestMs = now;
  }
}
