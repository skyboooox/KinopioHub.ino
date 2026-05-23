#ifndef KINOPIO_KINOPIOHUB_H
#define KINOPIO_KINOPIOHUB_H

#include <Arduino.h>
#include <Client.h>

#if __has_include(<WiFiClientSecure.h>)
#include <WiFiClientSecure.h>
#endif

#include "L2_Core/KinopioConfig.h"
#include "L2_Core/KinopioState.h"

class KinopioRuntime;

struct KinopioMessageView {
  const char* subject = nullptr;
  size_t subjectLength = 0;
  const char* replyTo = nullptr;
  size_t replyToLength = 0;
  const uint8_t* payload = nullptr;
  size_t payloadLength = 0;
};

typedef void (*KinopioMessageCallback)(const KinopioMessageView&, void* userData);
typedef void (*KinopioReplyCallback)(const KinopioMessageView&, void* userData);

class KinopioResponder {
 public:
  KinopioResponder() = default;
  bool replyJson(const char* json);
  bool replyJson(const char* json, size_t length);
  bool replied() const { return _replied; }

 private:
  friend class KinopioRuntime;
  KinopioResponder(KinopioRuntime* runtime, const char* replyTo);

  KinopioRuntime* _runtime = nullptr;
  const char* _replyTo = nullptr;
  bool _replied = false;
};

typedef void (*KinopioServiceCallback)(const KinopioMessageView&, KinopioResponder&, void* userData);

class KinopioHub {
 public:
  explicit KinopioHub(Client& client);
#if __has_include(<WiFiClientSecure.h>)
  explicit KinopioHub(WiFiClientSecure& client);
#endif
  ~KinopioHub();

  bool begin(const char* host, uint16_t port, const KinopioHubConfig& config = KinopioHubConfig());
  void loop();
  void stop();
  bool connected() const;

  bool publishJson(const char* subject, const char* json, const char* replyTo = nullptr);
  bool publishJson(const char* subject, const char* json, size_t length, const char* replyTo = nullptr);
  bool pub(const char* scope, const char* variable, const char* json);

  bool subscribe(const char* subject, KinopioMessageCallback callback, void* userData = nullptr, const char* queue = nullptr);
  bool sub(const char* scope, const char* variable, KinopioMessageCallback callback, void* userData = nullptr, const char* queue = nullptr);

  bool request(const char* subject,
               const char* json,
               KinopioReplyCallback callback,
               void* userData = nullptr,
               uint32_t timeoutMs = 3000);
  bool req(const char* scope,
           const char* variable,
           const char* json,
           KinopioReplyCallback callback,
           void* userData = nullptr,
           uint32_t timeoutMs = 3000);

  bool serve(const char* subject, KinopioServiceCallback callback, void* userData = nullptr, const char* queue = nullptr);
  bool serve(const char* scope, const char* variable, KinopioServiceCallback callback, void* userData = nullptr);

  KinopioError lastError() const;
  const char* lastErrorMessage() const;

 private:
  Client* _client = nullptr;
#if __has_include(<WiFiClientSecure.h>)
  WiFiClientSecure* _tlsClient = nullptr;
#endif
  KinopioRuntime* _runtime = nullptr;
};

#endif
