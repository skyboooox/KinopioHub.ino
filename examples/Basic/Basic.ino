#include <WiFi.h>
#include <KinopioHub.h>

kinopio::Hub hub;

void setup() {
  Serial.begin(115200);
  WiFi.begin("YOUR_WIFI_SSID", "YOUR_WIFI_PASSWORD");
  kinopio::Config config;
  config.namespaceName = "demo";
  hub.begin(config);
  auto battery = hub.scope("devices").var("battery");
  battery.watch([](const kinopio::Variable& value) {
    serializeJson(value.value(), Serial);
    Serial.println();
  });
  battery.set(80);
}

void loop() {
  hub.loop();
  delay(1);
}
