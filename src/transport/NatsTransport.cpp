#include "NatsTransport.h"

// Keep diagnostics through lastError(); avoid dependency log strings in flash.
#ifndef CORE_DEBUG_LEVEL
#define CORE_DEBUG_LEVEL 0
#endif
#include <Arduino.h>
#include <WiFi.h>
#include <set>
#include <map>
#include <algorithm>
#include <utility>

#include <ctime>
#include <mbedtls/x509_crt.h>

namespace {
// The prebuilt Arduino SDK omits native date checking. Use its certificate
// parser and verification callback; never clear trust or hostname errors.
int certificateDates(void*, mbedtls_x509_crt* certificate, int, uint32_t* flags) {
  const time_t now = time(nullptr);
  struct tm utc{};
  if (now < 1577836800 || !gmtime_r(&now, &utc)) {
    *flags |= MBEDTLS_X509_BADCERT_FUTURE;
    return 0;
  }
  const int current[] = {utc.tm_year + 1900, utc.tm_mon + 1, utc.tm_mday,
                         utc.tm_hour, utc.tm_min, utc.tm_sec};
  auto compare = [&](const mbedtls_x509_time& date) {
    const int fields[] = {date.year, date.mon, date.day, date.hour, date.min, date.sec};
    for (size_t i = 0; i < 6; ++i) {
      if (current[i] != fields[i]) return current[i] < fields[i] ? -1 : 1;
    }
    return 0;
  };
  if (compare(certificate->valid_from) < 0) *flags |= MBEDTLS_X509_BADCERT_FUTURE;
  if (compare(certificate->valid_to) > 0) *flags |= MBEDTLS_X509_BADCERT_EXPIRED;
  return 0;
}
}
#define NATS_CERT_VERIFY_CALLBACK certificateDates
// This adapter accepts explicit PEM trust roots only.
#define NATS_DISABLE_CERTIFICATE_BUNDLE

#include "../vendor/espidf-nats/espidf_nats/config.h"
#undef NATS_MAX_ARGV
#define NATS_MAX_ARGV 6
#undef NATS_MAX_LINE_SIZE
#undef NATS_MAX_PAYLOAD_SIZE
#undef NATS_MAX_HEADER_LEN
#undef NATS_MAX_SUBSCRIPTIONS
#define NATS_MAX_LINE_SIZE 4096
#define NATS_MAX_PAYLOAD_SIZE 16384
#define NATS_MAX_HEADER_LEN 2048
#define NATS_MAX_SUBSCRIPTIONS 32
#include "../vendor/espidf-nats/espidf_nats.h"

namespace kinopio {
namespace {
// The upstream library owns TLS and NATS framing. This changes only TLS timing.
class TlsFirstTransport : public TcpTransport {
 public:
  bool connect(const nats_transport_config_t* config) override {
    if (!TcpTransport::connect(config)) return false;
    if (!upgrade_to_tls(config->tls_config)) {
      disconnect();
      return false;
    }
    return true;
  }
};

bool validSubject(const std::string& subject, bool wildcard) {
  if (subject.empty() || subject.size() > 1024 || subject.front() == '.' || subject.back() == '.') return false;
  size_t start = 0;
  while (start < subject.size()) {
    size_t end = subject.find('.', start);
    if (end == std::string::npos) end = subject.size();
    const std::string token = subject.substr(start, end - start);
    if (token.empty()) return false;
    if (token == "*" || token == ">") {
      if (!wildcard || (token == ">" && end != subject.size())) return false;
    } else {
      for (unsigned char c : token) if (c <= 32 || c == 127 || c == '*' || c == '>') return false;
    }
    start = end + 1;
  }
  return true;
}
}

struct NatsTransport::Impl {
  TransportConfig config;
  Handler handler;
  std::shared_ptr<NATS> client;
  std::set<std::string> subscriptions;
  std::string error;
  uint64_t generation = 0;
  bool inCallback = false;
  bool flushing = false;
  bool verified = false;
  uint64_t verification = 0;
  uint32_t verificationStarted = 0;
  std::map<int, MessageHandler> messages;
  static Impl* dispatching;
  static uint64_t dispatchGeneration;

  std::string nativeError() const {
    if (!client) return "Transport is closed";
    std::string result = client->last_error_string();
    if (auto transport = client->get_transport()) {
      result += "; ";
      result += transport->get_error_string();
    }
    return result;
  }

  static void receive(NATS::msg message) {
    Impl* self = dispatching;
    if (!self || self->generation != dispatchGeneration || !self->handler || message.size < 0 || static_cast<size_t>(message.size) > self->config.maxPayload) return;
    auto found = self->messages.find(message.sid);
    if (found != self->messages.end()) {
      auto callback = found->second;
      self->inCallback = true;
      callback(message.subject ? message.subject : "",
               std::string(message.data ? message.data : "", message.size),
               message.reply ? message.reply : "",
               std::string(message.headers ? message.headers : "", message.header_size));
      self->inCallback = false;
      return;
    }
    // Copy the callable so close()/begin() from a watcher cannot destroy it.
    Handler callback = self->handler;
    self->inCallback = true;
    callback(message.subject ? message.subject : "", std::string(message.data ? message.data : "", message.size), message.reply ? message.reply : "");
    self->inCallback = false;
  }
};
NatsTransport::Impl* NatsTransport::Impl::dispatching = nullptr;
uint64_t NatsTransport::Impl::dispatchGeneration = 0;

NatsTransport::NatsTransport() : impl_(new Impl) {}
NatsTransport::~NatsTransport() = default;

bool NatsTransport::begin(const TransportConfig& config, Handler handler) {
  end();
  if (config.tls && time(nullptr) < 1577836800) {
    impl_->error = "CLOCK_REQUIRED";
    return false;
  }
  if (config.host.empty() || !config.port || config.maxPayload == 0 || config.maxPayload > NATS_MAX_PAYLOAD_SIZE ||
      config.user.size() > 1024 || config.password.size() > 1024 || config.token.size() > 1024 ||
      (config.tls && config.caCertificate.empty())) {
    impl_->error = "Invalid transport configuration (TLS requires a PEM CA certificate)";
    return false;
  }
  for (unsigned char c : config.token) {
    if (c < 32 || c == '"' || c == '\\') { impl_->error = "Unsupported token character"; return false; }
  }
  impl_->config = config;
  impl_->handler = std::move(handler);
  nats_tls_config_t tls{};
  tls.enabled = config.tls;
  tls.ca_cert = impl_->config.caCertificate.c_str();
  tls.ca_cert_len = impl_->config.caCertificate.size() + 1;
  tls.server_name = impl_->config.host.c_str();
  impl_->client.reset(new NATS(impl_->config.host.c_str(), config.port, impl_->config.user.c_str(), impl_->config.password.c_str(), config.tls ? &tls : nullptr));
  impl_->client->message_buffering_enabled = false;
  impl_->client->max_pending_messages = 0;
  impl_->client->max_reconnect_attempts = -1;
  nats_auth_config_t auth{};
  auth.method = config.token.empty() ? (config.user.empty() ? NATS_AUTH_NONE : NATS_AUTH_USER_PASS) : NATS_AUTH_TOKEN;
  auth.token = impl_->config.token.c_str();
  impl_->client->set_auth(&auth);
  impl_->client->set_transport(config.tls && config.tlsFirst
                                   ? static_cast<::NatsTransport*>(new TlsFirstTransport)
                                   : static_cast<::NatsTransport*>(new TcpTransport), true);
  impl_->error.clear();
  return true;
}

void NatsTransport::loop() {
  if (!impl_->client || impl_->inCallback || impl_->flushing) return;
  if (WiFi.status() != WL_CONNECTED) {
    if (impl_->client->connected) impl_->client->disconnect();
    impl_->verified = false;
    impl_->verification = 0;
    return;
  }
  // A callback may close or replace the client; retain this call's client until
  // the upstream parser has released its active subscription and returned.
  auto client = impl_->client;
  const uint64_t generation = impl_->generation;
  Impl* previous = Impl::dispatching;
  const uint64_t previousGeneration = Impl::dispatchGeneration;
  Impl::dispatching = impl_.get();
  Impl::dispatchGeneration = generation;
  client->process();
  if (impl_->generation == generation) {
    if (!client->connected || !client->get_transport()->is_connected()) {
      impl_->verified = false;
      impl_->verification = 0;
      impl_->error = impl_->nativeError();
      client->disconnect();
    }
    if (client->connected && !impl_->verified) {
      if (!impl_->verification) {
        impl_->verification = client->begin_flush();
        impl_->verificationStarted = millis();
      } else if (client->flush_complete(impl_->verification)) {
        impl_->verified = true;
        impl_->verification = 0;
        impl_->error.clear();
      } else if (uint32_t(millis() - impl_->verificationStarted) >= 3000) {
        impl_->error = "Authentication PONG timed out";
        impl_->verification = 0;
        client->disconnect();
      }
    }
  }
  Impl::dispatching = previous;
  Impl::dispatchGeneration = previousGeneration;
}

bool NatsTransport::connected() const { return impl_->client && impl_->client->connected && impl_->verified; }

bool NatsTransport::publish(const std::string& subject, const std::string& payload, const std::string& reply) {
  if (!connected()) {
    if (impl_->error.empty()) impl_->error = impl_->nativeError();
    return false;
  }
  if (!validSubject(subject, false) || (!reply.empty() && !validSubject(reply, false)) || payload.size() > impl_->config.maxPayload || payload.find('\0') != std::string::npos) {
    impl_->error = "Invalid subject or payload limit exceeded";
    return false;
  }
  const uint64_t sent = impl_->client->get_metrics().msgs_sent;
  impl_->client->publish(subject.c_str(), payload.c_str(), reply.empty() ? nullptr : reply.c_str());
  const bool success = connected() && impl_->client->get_metrics().msgs_sent > sent;
  if (!success) impl_->error = impl_->nativeError();
  return success;
}

bool NatsTransport::subscribe(const std::string& subject) {
  if (!connected()) return false;
  if (impl_->subscriptions.count(subject)) return true;
  if (!validSubject(subject, true) || impl_->subscriptions.size() >= NATS_MAX_SUBSCRIPTIONS) { impl_->error = "Invalid subject or subscription limit exceeded"; return false; }
  if (impl_->client->subscribe(subject.c_str(), Impl::receive) < 0) return false;
  impl_->subscriptions.insert(subject);
  return true;
}

int NatsTransport::subscribeMessage(const std::string& subject, MessageHandler handler) {
  if (!connected() || !validSubject(subject, false) || !handler) return -1;
  int sid = impl_->client->subscribe(subject.c_str(), Impl::receive);
  if (sid >= 0) impl_->messages.emplace(sid, std::move(handler));
  return sid;
}
void NatsTransport::unsubscribe(int sid) {
  if (impl_->client && impl_->messages.erase(sid)) impl_->client->unsubscribe(sid);
}
uint64_t NatsTransport::beginFlush() { return connected() ? impl_->client->begin_flush() : 0; }
bool NatsTransport::flushComplete(uint64_t receipt) const { return connected() && impl_->client->flush_complete(receipt); }
uint64_t NatsTransport::generation() const { return impl_->generation; }
size_t NatsTransport::maxPayload() const { return impl_->client ? std::min(impl_->config.maxPayload, impl_->client->max_payload()) : 0; }

bool NatsTransport::flush(uint32_t timeoutMs) {
  if (!connected() || impl_->inCallback || impl_->flushing || !timeoutMs) return false;
  impl_->flushing = true;
  auto client = impl_->client;
  Impl* previous = Impl::dispatching;
  const uint64_t previousGeneration = Impl::dispatchGeneration;
  const uint64_t generation = impl_->generation;
  Impl::dispatching = impl_.get();
  Impl::dispatchGeneration = generation;
  const bool success = client->flush(timeoutMs);
  Impl::dispatching = previous;
  Impl::dispatchGeneration = previousGeneration;
  impl_->flushing = false;
  if (!success && impl_->generation == generation) impl_->error = std::string(client->last_error_string()) +
        "; " + client->get_transport()->get_error_string();
  return success && impl_->generation == generation;
}

void NatsTransport::end() {
  ++impl_->generation;
  if (impl_->client) impl_->client->disconnect();
  impl_->client.reset();
  impl_->subscriptions.clear();
  impl_->messages.clear();
  impl_->verification = 0;
  impl_->handler = nullptr;
  impl_->verified = false;
}
std::string NatsTransport::lastError() const {
  if (!impl_->error.empty()) return impl_->error;
  return impl_->nativeError();
}

}  // namespace kinopio
