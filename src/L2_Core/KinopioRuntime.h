#ifndef KINOPIO_L2_CORE_KINOPIORUNTIME_H
#define KINOPIO_L2_CORE_KINOPIORUNTIME_H

#include <Arduino.h>
#include <Client.h>

#if __has_include(<WiFiClientSecure.h>)
#include <WiFiClientSecure.h>
#endif

#if defined(ESP32) && __has_include(<freertos/FreeRTOS.h>)
#include <freertos/FreeRTOS.h>
#endif

#include "../L3_Business/NatsSession.h"
#include "../L3_Business/RequestRegistry.h"
#include "../L3_Business/ServiceRegistry.h"
#include "../L3_Business/SubscriptionRegistry.h"
#include "Esp32TaskRunner.h"

class KinopioRuntime {
 public:
  explicit KinopioRuntime(Client& client);
#if __has_include(<WiFiClientSecure.h>)
  explicit KinopioRuntime(WiFiClientSecure& client);
#endif
  ~KinopioRuntime();

  bool begin(const char* host, uint16_t port, const KinopioHubConfig& config);
  void loop();
  void stop();
  bool connected() const;

  bool publishJson(const char* subject, const char* json, size_t length, const char* replyTo);
  bool subscribe(const char* subject, KinopioMessageCallback callback, void* userData, const char* queue);
  bool request(const char* subject, const char* json, size_t length, KinopioReplyCallback callback, void* userData, uint32_t timeoutMs);
  bool serve(const char* subject, KinopioServiceCallback callback, void* userData, const char* queue);
  bool replyJson(const char* replyTo, const char* json, size_t length);

  KinopioError lastError() const { return _error.code; }
  const char* lastErrorMessage() const { return _error.message; }

 private:
  enum class InboundQueueKind : uint8_t {
    Subscription = 0,
    Reply = 1,
    Service = 2,
  };

  enum class OutboundCommandKind : uint8_t {
    Publish = 0,
    Subscribe = 1,
    Unsubscribe = 2,
  };

  struct InboundQueueEntry {
    bool used = false;
    InboundQueueKind kind = InboundQueueKind::Subscription;
    KinopioMessageCallback messageCallback = nullptr;
    KinopioReplyCallback replyCallback = nullptr;
    KinopioServiceCallback serviceCallback = nullptr;
    void* userData = nullptr;
    char subject[KINOPIO_MAX_SUBJECT_LENGTH + 1] = {0};
    char replyTo[KINOPIO_MAX_SUBJECT_LENGTH + 1] = {0};
    uint16_t payloadLength = 0;
    uint8_t payload[KINOPIO_MAX_PAYLOAD_LENGTH + 1] = {0};
  };

  struct OutboundQueueEntry {
    bool used = false;
    OutboundCommandKind kind = OutboundCommandKind::Publish;
    uint16_t sid = 0;
    uint16_t payloadLength = 0;
    char subject[KINOPIO_MAX_SUBJECT_LENGTH + 1] = {0};
    char replyTo[KINOPIO_MAX_SUBJECT_LENGTH + 1] = {0};
    char queue[KINOPIO_MAX_QUEUE_LENGTH + 1] = {0};
    uint8_t payload[KINOPIO_MAX_PAYLOAD_LENGTH + 1] = {0};
  };

  bool ensureConnected();
  bool reconnectNow();
  bool restoreBindings();
  void networkTick();
  bool processOutboundQueue();
  void clearBindingCommandsAfterRestore();
  bool requestStillPending(uint16_t sid, const char* inbox) const;
  bool bindingStillPresent(uint16_t sid, const char* subject, const char* queue) const;

  bool allocateSubscription(const char* subject, const char* queue, KinopioMessageCallback callback, void* userData, uint16_t& sidOut);
  bool allocateRequest(const char* inbox, KinopioReplyCallback callback, void* userData, uint32_t deadlineMs, uint16_t& sidOut);
  bool allocateService(const char* subject, const char* queue, KinopioServiceCallback callback, void* userData, uint16_t& sidOut);

  bool enqueueSubscriptionCallback(KinopioMessageCallback callback, void* userData, const NatsMessageFrame& frame);
  bool enqueueReplyCallback(KinopioReplyCallback callback, void* userData, const NatsMessageFrame& frame);
  bool enqueueServiceCallback(KinopioServiceCallback callback, void* userData, const NatsMessageFrame& frame);
  bool enqueuePublishCommand(const char* subject, const char* replyTo, const char* json, size_t length, uint16_t sid);
  bool enqueueSubscribeCommand(const char* subject, const char* queue, uint16_t sid);
  bool enqueueUnsubscribeCommand(uint16_t sid);
  bool copyOutboundHead(OutboundQueueEntry& entry) const;
  void popOutboundHead();
  bool inboundQueueHasCapacity() const;
  void drainInboundQueue();
  void cleanupTimedOutRequests(uint32_t now);
  void dispatchFrame(const NatsMessageFrame& frame);
  void setError(KinopioError code, const char* message);
  bool validateJsonPayload(const char* json, size_t length);
  bool startIoTask();
  void stopIoTask();
  bool waitForInitialConnect();
  bool connectionStateConnected() const;
  bool performanceModeEnabled() const { return _config.performanceMode; }
  static void ioTaskStep(void* userData);

  void lock();
  void unlock();

  Client& _client;
#if __has_include(<WiFiClientSecure.h>)
  WiFiClientSecure* _tlsClient = nullptr;
#endif
  NatsSession _session;
  AuthProvider _authProvider;
  KinopioHubConfig _config;
  KinopioConnectionState _state = KinopioConnectionState::Idle;
  KinopioErrorState _error;
  char _host[96] = {0};
  uint16_t _port = 0;
  uint16_t _nextSid = 1;
  uint32_t _lastConnectAttemptMs = 0;
  uint32_t _lastPingMs = 0;
  uint8_t _outstandingPings = 0;
  bool _started = false;
  bool _clientConnected = false;
  uint8_t _inboundHead = 0;
  uint8_t _inboundTail = 0;
  uint8_t _inboundCount = 0;
  uint8_t _outboundHead = 0;
  uint8_t _outboundTail = 0;
  uint8_t _outboundCount = 0;

  SubscriptionEntry _subscriptions[16];
  RequestEntry _requests[8];
  ServiceEntry _services[8];
  InboundQueueEntry _inboundQueue[8];
  OutboundQueueEntry _outboundQueue[16];
  SubscriptionRegistry _subscriptionRegistry;
  Esp32TaskRunner _taskRunner;

#if defined(ESP32) && __has_include(<freertos/FreeRTOS.h>)
  mutable portMUX_TYPE _lockMux = portMUX_INITIALIZER_UNLOCKED;
#endif
};

#endif
