#ifndef KINOPIO_L4_ATOM_ESP32TLSUPGRADECLIENT_H
#define KINOPIO_L4_ATOM_ESP32TLSUPGRADECLIENT_H

#include <Arduino.h>

#if defined(ESP32) && __has_include(<WiFi.h>) && __has_include(<WiFiClientSecure.h>)
#include <WiFi.h>
#define protected public
#include <WiFiClientSecure.h>
#undef protected

#include "../L2_Core/KinopioConfig.h"
#include "../L2_Core/KinopioState.h"

class Esp32TlsUpgradeClient : public WiFiClientSecure {
 public:
  Esp32TlsUpgradeClient() = default;

  void copySettingsFrom(const WiFiClientSecure& source, const KinopioHubConfig& config);
  bool adoptConnectedSocket(int socketFd,
                            const IPAddress& address,
                            const char* host,
                            uint32_t timeoutMs,
                            KinopioErrorState& error);
};
#endif

#endif
