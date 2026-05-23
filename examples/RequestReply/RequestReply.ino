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

WiFiClientSecure gClient;
KinopioHub gHub(gClient);
KinopioHubConfig gConfig;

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

void onReply(const KinopioMessageView& message, void* userData) {
  (void)userData;
  Serial.print("reply=");
  Serial.write(message.payload, message.payloadLength);
  Serial.println();
}

void onRequest(const KinopioMessageView& message, KinopioResponder& responder, void* userData) {
  (void)message;
  (void)userData;
  responder.replyJson("{\"ok\":true,\"handledBy\":\"esp32\"}");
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
    Serial.print("BEGIN FAIL ");
    Serial.println(gHub.lastErrorMessage());
    return;
  }
  Serial.println("BEGIN PASS");

  if (!gHub.serve("math", "calculator", onRequest)) {
    Serial.print("SERVE FAIL ");
    Serial.println(gHub.lastErrorMessage());
  } else {
    Serial.println("SERVE PASS");
  }

  if (!gHub.req("math", "calculator", "{\"operation\":\"ping\"}", onReply)) {
    Serial.print("REQ FAIL ");
    Serial.println(gHub.lastErrorMessage());
  } else {
    Serial.println("REQ PASS");
  }
}

void loop() {
  gHub.loop();
}
