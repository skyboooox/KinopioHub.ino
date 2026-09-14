#include <WiFi.h>
#include <KinopioHub.h>

kinopio::Hub hub("workshop");
kinopio::Subscription responder;
bool requested = false;

void setup() {
  Serial.begin(115200);
  WiFi.begin("YOUR_WIFI_SSID", "YOUR_WIFI_PASSWORD");
  kinopio::Config config;
  if (!hub.begin(config)) Serial.println(hub.lastError().c_str());
  hub.var("battery").set(80);
}

void loop() {
  hub.loop();
  if (hub.connected() && !responder) {
    responder = hub.var("battery").handle([](JsonVariantConst) {
      return hub.var("battery").get(0);
    });
    if (!responder) Serial.println(hub.lastError().c_str());
  }
  if (responder.status().ready && !requested) {
    requested = true;
    hub.var("battery").req([](JsonVariantConst data, const std::string& error) {
      if (!error.empty()) Serial.println(error.c_str());
      else { serializeJson(data, Serial); Serial.println(); }
    });
  }
  delay(1);
}
