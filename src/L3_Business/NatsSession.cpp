#include "NatsSession.h"

#if defined(ESP32) && __has_include(<WiFi.h>)
#include <WiFi.h>
#endif

#include "../L4_Atom/TimeSource.h"

#if defined(ESP32) && __has_include(<WiFi.h>) && __has_include(<WiFiClientSecure.h>)
namespace {

struct WiFiClientSocketTransfer : public WiFiClient {
  struct DetachedSocket {
    int fd = -1;
    std::shared_ptr<WiFiClientSocketHandle> handle;
  };

  static DetachedSocket detach(WiFiClient& client) {
    WiFiClientSocketTransfer& access = reinterpret_cast<WiFiClientSocketTransfer&>(client);
    DetachedSocket detached;
    detached.fd = access.fd();
    detached.handle = std::move(access.clientSocketHandle);
    access._rxBuffer.reset();
    access._connected = false;
    return detached;
  }
};

}  // namespace
#endif

bool NatsSession::connect(const char* host,
                          uint16_t port,
                          const KinopioHubConfig& config,
                          const AuthProvider& authProvider,
                          KinopioErrorState& error) {
  disconnect();
  _lineBuffer.reset();
  memset(&_serverInfo, 0, sizeof(_serverInfo));
  if (!connectActiveClient(host, port, config, authProvider, error)) {
    disconnect();
    return false;
  }
  return true;
}

void NatsSession::disconnect() {
  if (_activeClient == &_client && _client.connected()) {
    _client.stop();
  }
#if defined(ESP32) && __has_include(<WiFi.h>) && __has_include(<WiFiClientSecure.h>)
  _clearClient.stop();
  _upgradedClient.stop();
  _transferredSocketHandle.reset();
#endif
  _activeClient = &_client;
  _lineBuffer.reset();
}

bool NatsSession::isConnected() const {
  return const_cast<NatsSession*>(this)->activeClient().connected();
}

bool NatsSession::sendPing(uint32_t timeoutMs) {
  return KinopioNatsProtocol::writePing(activeClient(), timeoutMs);
}

bool NatsSession::sendPong(uint32_t timeoutMs) {
  return KinopioNatsProtocol::writePong(activeClient(), timeoutMs);
}

bool NatsSession::sendSub(const char* subject, uint16_t sid, const char* queue, uint32_t timeoutMs) {
  return KinopioNatsProtocol::writeSub(activeClient(), subject, sid, queue, timeoutMs);
}

bool NatsSession::sendUnsub(uint16_t sid, uint32_t timeoutMs) {
  return KinopioNatsProtocol::writeUnsub(activeClient(), sid, timeoutMs);
}

bool NatsSession::sendPub(const char* subject, const char* replyTo, const uint8_t* payload, size_t length, uint32_t timeoutMs) {
  return KinopioNatsProtocol::writePub(activeClient(), subject, replyTo, payload, length, timeoutMs);
}

bool NatsSession::poll(NatsMessageFrame& frame, uint32_t timeoutMs) {
  if (!KinopioNatsProtocol::readLine(activeClient(), _lineBuffer)) {
    return false;
  }
  const bool parsed = KinopioNatsProtocol::parseLine(_lineBuffer.data(), frame);
  _lineBuffer.reset();
  if (!parsed) {
    return false;
  }
  if (frame.op == NatsOp::Message) {
    return KinopioNatsProtocol::readMessagePayload(activeClient(), frame, timeoutMs);
  }
  return true;
}

bool NatsSession::connectActiveClient(const char* host,
                                      uint16_t port,
                                      const KinopioHubConfig& config,
                                      const AuthProvider& authProvider,
                                      KinopioErrorState& error) {
#if defined(ESP32) && __has_include(<WiFi.h>) && __has_include(<WiFiClientSecure.h>)
  if (_secureTemplate != nullptr && config.security != KinopioSecurity::PlainTcp) {
    IPAddress address;
    if (!WiFi.hostByName(host, address)) {
      error.code = KinopioError::Network;
      strncpy(error.message, "DNS lookup failed", sizeof(error.message) - 1);
      return false;
    }
    if (!_clearClient.connect(address, port, static_cast<int32_t>(config.connectTimeoutMs))) {
      error.code = KinopioError::Network;
      strncpy(error.message, "socket connect failed", sizeof(error.message) - 1);
      return false;
    }
    _activeClient = &_clearClient;
    if (!waitForInfo(error, config.connectTimeoutMs)) {
      return false;
    }

    const WiFiClientSocketTransfer::DetachedSocket transferredSocket = WiFiClientSocketTransfer::detach(_clearClient);
    if (transferredSocket.fd < 0 || !transferredSocket.handle) {
      error.code = KinopioError::Network;
      strncpy(error.message, "socket transfer failed", sizeof(error.message) - 1);
      return false;
    }
    _transferredSocketHandle = transferredSocket.handle;
    _upgradedClient.copySettingsFrom(*_secureTemplate, config);
    if (!_upgradedClient.adoptConnectedSocket(transferredSocket.fd, address, host, config.connectTimeoutMs, error)) {
      return false;
    }
    _activeClient = &_upgradedClient;

    char connectJson[KINOPIO_MAX_LINE_LENGTH] = {0};
    if (!authProvider.buildConnectJson(config, _serverInfo, connectJson, sizeof(connectJson), error)) {
      return false;
    }
    if (!KinopioNatsProtocol::writeConnect(activeClient(), connectJson, config.commandTimeoutMs) ||
        !KinopioNatsProtocol::writePing(activeClient(), config.commandTimeoutMs)) {
      error.code = KinopioError::Network;
      strncpy(error.message, "failed to send connect", sizeof(error.message) - 1);
      return false;
    }
    return waitForHandshakePong(error, config.commandTimeoutMs);
  }
#endif

  if (!_client.connect(host, port)) {
    error.code = KinopioError::Network;
    strncpy(error.message, "socket connect failed", sizeof(error.message) - 1);
    return false;
  }
  _activeClient = &_client;
  _client.setTimeout(config.commandTimeoutMs);
  if (!waitForInfo(error, config.connectTimeoutMs)) {
    return false;
  }
  char connectJson[KINOPIO_MAX_LINE_LENGTH] = {0};
  if (!authProvider.buildConnectJson(config, _serverInfo, connectJson, sizeof(connectJson), error)) {
    return false;
  }
  if (!KinopioNatsProtocol::writeConnect(activeClient(), connectJson, config.commandTimeoutMs) ||
      !KinopioNatsProtocol::writePing(activeClient(), config.commandTimeoutMs)) {
    error.code = KinopioError::Network;
    strncpy(error.message, "failed to send connect", sizeof(error.message) - 1);
    return false;
  }
  return waitForHandshakePong(error, config.commandTimeoutMs);
}

bool NatsSession::waitForInfo(KinopioErrorState& error, uint32_t timeoutMs) {
  const uint32_t effectiveTimeoutMs = timeoutMs == 0 ? 5000 : timeoutMs;
  const uint32_t deadline = KinopioTimeSource::nowMs() + effectiveTimeoutMs;
  NatsMessageFrame frame;
  while (!KinopioTimeSource::expired(KinopioTimeSource::nowMs(), deadline)) {
    if (!poll(frame, 100)) {
      delay(1);
      continue;
    }
    if (frame.op == NatsOp::Info) {
      _serverInfo = frame.info;
      return true;
    }
    if (frame.op == NatsOp::Error) {
      error.code = KinopioError::Protocol;
      strncpy(error.message, frame.errorText, sizeof(error.message) - 1);
      return false;
    }
  }
  error.code = KinopioError::Timeout;
  strncpy(error.message, "timeout waiting for INFO", sizeof(error.message) - 1);
  return false;
}

bool NatsSession::waitForHandshakePong(KinopioErrorState& error, uint32_t timeoutMs) {
  const uint32_t deadline = KinopioTimeSource::nowMs() + timeoutMs;
  NatsMessageFrame frame;
  while (!KinopioTimeSource::expired(KinopioTimeSource::nowMs(), deadline)) {
    if (!poll(frame, timeoutMs)) {
      delay(1);
      continue;
    }
    if (frame.op == NatsOp::Ping) {
      if (!KinopioNatsProtocol::writePong(activeClient(), timeoutMs)) {
        error.code = KinopioError::Network;
        strncpy(error.message, "failed to answer PING", sizeof(error.message) - 1);
        return false;
      }
      continue;
    }
    if (frame.op == NatsOp::Pong) {
      return true;
    }
    if (frame.op == NatsOp::Error) {
      error.code = KinopioError::Protocol;
      strncpy(error.message, frame.errorText, sizeof(error.message) - 1);
      return false;
    }
  }
  error.code = KinopioError::Timeout;
  strncpy(error.message, "timeout waiting for PONG", sizeof(error.message) - 1);
  return false;
}

Client& NatsSession::activeClient() {
  return *_activeClient;
}
