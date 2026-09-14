#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <string>

namespace kinopio {

struct TransportConfig {
  std::string host;
  uint16_t port = 4222;
  std::string user, password, token, caCertificate;
  bool tls = false;
  bool tlsFirst = true;
  size_t maxPayload = 16384;
};

// Call from one Arduino task. Payloads and configuration are owned copies.
// Callbacks may close/reconfigure the client, but must not delete its owner.
class NatsTransport {
 public:
  using Handler = std::function<void(const std::string&, const std::string&, const std::string&)>;
  using MessageHandler = std::function<void(const std::string&, const std::string&, const std::string&, const std::string&)>;
  NatsTransport();
  ~NatsTransport();
  NatsTransport(const NatsTransport&) = delete;
  NatsTransport& operator=(const NatsTransport&) = delete;
  bool begin(const TransportConfig& config, Handler handler);
  void loop();
  bool connected() const;
  bool publish(const std::string& subject, const std::string& payload, const std::string& reply = "");
  bool subscribe(const std::string& subject);
  int subscribeMessage(const std::string& subject, MessageHandler handler);
  void unsubscribe(int sid);
  uint64_t beginFlush();
  bool flushComplete(uint64_t receipt) const;
  uint64_t generation() const;
  size_t maxPayload() const;
  bool flush(uint32_t timeoutMs = 5000);
  void end();
  std::string lastError() const;
 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

}  // namespace kinopio
