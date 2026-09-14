#include <WiFi.h>
#include <KinopioHub.h>

kinopio::Hub hub("demo");

void setup() {
  Serial.begin(115200);
  WiFi.begin("YOUR_WIFI_SSID", "YOUR_WIFI_PASSWORD");
  kinopio::Config config;
  hub.begin(config);
  auto battery = hub.var("battery");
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
