#ifndef KINOPIO_L4_ATOM_ESP32PLATFORM_H
#define KINOPIO_L4_ATOM_ESP32PLATFORM_H

#include <Arduino.h>

#if defined(ESP32)
#include <esp_system.h>
#endif

namespace KinopioPlatform {

inline uint32_t monotonicMillis() {
  return millis();
}

inline uint32_t random32() {
#if defined(ESP32)
  return static_cast<uint32_t>(esp_random());
#else
  return static_cast<uint32_t>(micros() ^ millis());
#endif
}

}  // namespace KinopioPlatform

#endif
