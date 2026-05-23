#ifndef KINOPIO_L3_BUSINESS_NATSSESSION_H
#define KINOPIO_L3_BUSINESS_NATSSESSION_H

#include <Arduino.h>
#include <Client.h>

#if defined(ESP32) && __has_include(<WiFi.h>)
#include <WiFi.h>
#endif
#if __has_include(<WiFiClientSecure.h>)
#include <WiFiClientSecure.h>
#endif

#include "../L2_Core/KinopioConfig.h"
#include "../L2_Core/KinopioState.h"
#include "../L4_Atom/Esp32TlsUpgradeClient.h"
#include "../L4_Atom/FixedBuffer.h"
#include "../L4_Atom/NatsProtocol.h"
#include "AuthProvider.h"

class NatsSession {
 public:
  explicit NatsSession(Client& client) : _client(client) {}
#if __has_include(<WiFiClientSecure.h>)
  explicit NatsSession(WiFiClientSecure& client) : _client(client), _secureTemplate(&client) {}
#endif

  bool connect(const char* host,
               uint16_t port,
               const KinopioHubConfig& config,
               const AuthProvider& authProvider,
               KinopioErrorState& error);
  void disconnect();
  bool isConnected() const;
  bool sendPing(uint32_t timeoutMs);
  bool sendPong(uint32_t timeoutMs);
  bool sendSub(const char* subject, uint16_t sid, const char* queue, uint32_t timeoutMs);
  bool sendUnsub(uint16_t sid, uint32_t timeoutMs);
  bool sendPub(const char* subject, const char* replyTo, const uint8_t* payload, size_t length, uint32_t timeoutMs);
  bool poll(NatsMessageFrame& frame, uint32_t timeoutMs);
  const NatsServerInfo& serverInfo() const { return _serverInfo; }

 private:
  bool connectActiveClient(const char* host,
                           uint16_t port,
                           const KinopioHubConfig& config,
                           const AuthProvider& authProvider,
                           KinopioErrorState& error);
  bool waitForInfo(KinopioErrorState& error, uint32_t timeoutMs);
  bool waitForHandshakePong(KinopioErrorState& error, uint32_t timeoutMs);
  Client& activeClient();

  Client& _client;
#if defined(ESP32) && __has_include(<WiFi.h>) && __has_include(<WiFiClientSecure.h>)
  WiFiClientSecure* _secureTemplate = nullptr;
  WiFiClient _clearClient;
  Esp32TlsUpgradeClient _upgradedClient;
  std::shared_ptr<WiFiClientSocketHandle> _transferredSocketHandle;
#endif
  Client* _activeClient = &_client;
  FixedBuffer<KINOPIO_MAX_LINE_LENGTH> _lineBuffer;
  NatsServerInfo _serverInfo;
};

#endif
