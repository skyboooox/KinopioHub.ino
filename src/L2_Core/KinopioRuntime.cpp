#include "KinopioRuntime.h"

#include <stdio.h>
#include <string.h>

#include "../KinopioHub.h"
#include "../L3_Business/KinopioSubjects.h"
#include "../L4_Atom/InboxToken.h"
#include "../L4_Atom/SubjectValidation.h"
#include "../L4_Atom/TimeSource.h"

namespace {

constexpr uint8_t kInboundQueueCapacity = 8;
constexpr uint8_t kOutboundQueueCapacity = 16;

uint8_t clampCapacity(uint8_t value, uint8_t maxValue) {
  if (value == 0) {
    return 1;
  }
  return value > maxValue ? maxValue : value;
}

}  // namespace

KinopioRuntime::KinopioRuntime(Client& client) : _client(client), _session(client) {}

#if __has_include(<WiFiClientSecure.h>)
KinopioRuntime::KinopioRuntime(WiFiClientSecure& client)
    : _client(client), _tlsClient(&client), _session(client) {}
#endif

KinopioRuntime::~KinopioRuntime() {
  stopIoTask();
  _session.disconnect();
}

bool KinopioRuntime::begin(const char* host, uint16_t port, const KinopioHubConfig& config) {
  stopIoTask();
  _session.disconnect();
  _started = false;
  _clientConnected = false;

  if (!KinopioSubjectValidation::isNonEmpty(host) || port == 0) {
    setError(KinopioError::InvalidArgument, "invalid host or port");
    return false;
  }
  if (strlen(host) >= sizeof(_host)) {
    setError(KinopioError::Capacity, "host too long");
    return false;
  }

  strncpy(_host, host, sizeof(_host) - 1);
  _host[sizeof(_host) - 1] = '\0';
  _port = port;
  _config = config;
  _config.maxSubscriptions = clampCapacity(_config.maxSubscriptions, 16);
  _config.maxRequests = clampCapacity(_config.maxRequests, 8);
  _config.maxServices = clampCapacity(_config.maxServices, 8);
  if (_config.ioTaskStackWords == 0) {
    _config.ioTaskStackWords = 24576;
  }
  if (_config.ioTaskPriority == 0) {
    _config.ioTaskPriority = 1;
  }
  if (_config.ioTaskDelayMs == 0) {
    _config.ioTaskDelayMs = 1;
  }

#if __has_include(<WiFiClientSecure.h>)
  if (_config.security == KinopioSecurity::TlsInsecureNoVerify && _tlsClient != nullptr) {
    _tlsClient->setInsecure();
  }
  if (_config.security == KinopioSecurity::PlainTcp && _tlsClient != nullptr) {
    setError(KinopioError::InvalidArgument, "PlainTcp requires Client without TLS wrapper");
    return false;
  }
#endif

  lock();
  _state = KinopioConnectionState::WaitingReconnect;
  _error = KinopioErrorState();
  _lastConnectAttemptMs = 0;
  _lastPingMs = 0;
  _outstandingPings = 0;
  _inboundHead = 0;
  _inboundTail = 0;
  _inboundCount = 0;
  _outboundHead = 0;
  _outboundTail = 0;
  _outboundCount = 0;
  for (uint8_t index = 0; index < kInboundQueueCapacity; ++index) {
    _inboundQueue[index] = InboundQueueEntry();
  }
  for (uint8_t index = 0; index < kOutboundQueueCapacity; ++index) {
    _outboundQueue[index] = OutboundQueueEntry();
  }
  for (uint8_t index = 0; index < sizeof(_requests) / sizeof(_requests[0]); ++index) {
    _requests[index] = RequestEntry();
  }
  _started = true;
  unlock();

  if (!_config.performanceMode) {
    return ensureConnected();
  }
  if (!startIoTask()) {
    return false;
  }
  return waitForInitialConnect();
}

void KinopioRuntime::loop() {
  if (!_started) {
    return;
  }
  if (_config.performanceMode) {
    drainInboundQueue();
    return;
  }
  networkTick();
  drainInboundQueue();
}

void KinopioRuntime::stop() {
  stopIoTask();
  _session.disconnect();
  lock();
  _state = KinopioConnectionState::Idle;
  _started = false;
  _clientConnected = false;
  _outstandingPings = 0;
  _inboundHead = 0;
  _inboundTail = 0;
  _inboundCount = 0;
  _outboundHead = 0;
  _outboundTail = 0;
  _outboundCount = 0;
  for (uint8_t index = 0; index < kInboundQueueCapacity; ++index) {
    _inboundQueue[index] = InboundQueueEntry();
  }
  for (uint8_t index = 0; index < kOutboundQueueCapacity; ++index) {
    _outboundQueue[index] = OutboundQueueEntry();
  }
  for (uint8_t index = 0; index < sizeof(_requests) / sizeof(_requests[0]); ++index) {
    _requests[index] = RequestEntry();
  }
  unlock();
}

bool KinopioRuntime::connected() const {
  return const_cast<KinopioRuntime*>(this)->connectionStateConnected();
}

bool KinopioRuntime::publishJson(const char* subject, const char* json, size_t length, const char* replyTo) {
  if (!_started) {
    setError(KinopioError::State, "begin not called");
    return false;
  }
  if (!KinopioSubjectValidation::isValidSubject(subject) || (replyTo != nullptr && !KinopioSubjectValidation::isValidSubject(replyTo))) {
    setError(KinopioError::InvalidArgument, "invalid subject");
    return false;
  }
  if (!validateJsonPayload(json, length)) {
    return false;
  }

  if (_config.performanceMode) {
    if (!enqueuePublishCommand(subject, replyTo, json, length, 0)) {
      setError(KinopioError::Capacity, "outbound queue full");
      return false;
    }
    return true;
  }

  if (!ensureConnected()) {
    return false;
  }
  if (!_session.sendPub(subject, replyTo, reinterpret_cast<const uint8_t*>(json), length, _config.commandTimeoutMs)) {
    setError(KinopioError::Network, "publish failed");
    _session.disconnect();
    lock();
    _state = KinopioConnectionState::WaitingReconnect;
    _clientConnected = false;
    _outstandingPings = 0;
    unlock();
    return false;
  }
  return true;
}

bool KinopioRuntime::subscribe(const char* subject, KinopioMessageCallback callback, void* userData, const char* queue) {
  if (!_started) {
    setError(KinopioError::State, "begin not called");
    return false;
  }
  if (!KinopioSubjectValidation::isValidSubject(subject) || !KinopioSubjectValidation::isValidQueue(queue) || callback == nullptr) {
    setError(KinopioError::InvalidArgument, "invalid subscription");
    return false;
  }

  uint16_t sid = 0;
  if (!allocateSubscription(subject, queue, callback, userData, sid)) {
    setError(KinopioError::Capacity, "subscription capacity reached");
    return false;
  }

  if (_config.performanceMode) {
    if (_started && !enqueueSubscribeCommand(subject, queue, sid)) {
      lock();
      _subscriptionRegistry.remove(_config.maxSubscriptions, _subscriptions, sid);
      unlock();
      setError(KinopioError::Capacity, "outbound queue full");
      return false;
    }
    return true;
  }

  if (connected() && !_session.sendSub(subject, sid, queue, _config.commandTimeoutMs)) {
    lock();
    _subscriptionRegistry.remove(_config.maxSubscriptions, _subscriptions, sid);
    unlock();
    setError(KinopioError::Network, "SUB failed");
    _session.disconnect();
    lock();
    _state = KinopioConnectionState::WaitingReconnect;
    _clientConnected = false;
    _outstandingPings = 0;
    unlock();
    return false;
  }
  return true;
}

bool KinopioRuntime::request(const char* subject,
                             const char* json,
                             size_t length,
                             KinopioReplyCallback callback,
                             void* userData,
                             uint32_t timeoutMs) {
  if (!_started) {
    setError(KinopioError::State, "begin not called");
    return false;
  }
  if (!KinopioSubjectValidation::isValidSubject(subject) || callback == nullptr) {
    setError(KinopioError::InvalidArgument, "invalid request");
    return false;
  }
  if (!validateJsonPayload(json, length)) {
    return false;
  }

  if (!_config.performanceMode && !ensureConnected()) {
    return false;
  }

  char token[32] = {0};
  char inbox[KINOPIO_MAX_SUBJECT_LENGTH + 1] = {0};
  if (!KinopioInboxToken::writeToken(token, sizeof(token)) ||
      !KinopioSubjects::inbox(token, inbox, sizeof(inbox))) {
    setError(KinopioError::Capacity, "failed to build inbox");
    return false;
  }

  const uint32_t deadlineMs = KinopioTimeSource::nowMs() + timeoutMs;
  uint16_t sid = 0;
  if (!allocateRequest(inbox, callback, userData, deadlineMs, sid)) {
    setError(KinopioError::Capacity, "request capacity reached");
    return false;
  }

  if (_config.performanceMode) {
    if (!enqueueSubscribeCommand(inbox, nullptr, sid) ||
        !enqueuePublishCommand(subject, inbox, json, length, sid)) {
      lock();
      for (uint8_t index = 0; index < _config.maxRequests; ++index) {
        if (_requests[index].used && _requests[index].sid == sid) {
          _requests[index] = RequestEntry();
          break;
        }
      }
      unlock();
      setError(KinopioError::Capacity, "outbound queue full");
      return false;
    }
    return true;
  }

  if (!_session.sendSub(inbox, sid, nullptr, _config.commandTimeoutMs) ||
      !_session.sendPub(subject, inbox, reinterpret_cast<const uint8_t*>(json), length, _config.commandTimeoutMs)) {
    lock();
    for (uint8_t index = 0; index < _config.maxRequests; ++index) {
      if (_requests[index].used && _requests[index].sid == sid) {
        _requests[index] = RequestEntry();
        break;
      }
    }
    unlock();
    setError(KinopioError::Network, "request send failed");
    _session.disconnect();
    lock();
    _state = KinopioConnectionState::WaitingReconnect;
    _clientConnected = false;
    _outstandingPings = 0;
    unlock();
    return false;
  }
  return true;
}

bool KinopioRuntime::serve(const char* subject, KinopioServiceCallback callback, void* userData, const char* queue) {
  if (!_started) {
    setError(KinopioError::State, "begin not called");
    return false;
  }
  if (!KinopioSubjectValidation::isValidSubject(subject) ||
      !KinopioSubjectValidation::isValidQueue(queue) ||
      callback == nullptr) {
    setError(KinopioError::InvalidArgument, "invalid service");
    return false;
  }

  char serviceQueue[KINOPIO_MAX_QUEUE_LENGTH + 1] = {0};
  const char* effectiveQueue = queue;
  if (effectiveQueue == nullptr || effectiveQueue[0] == '\0') {
    if (!KinopioSubjects::serviceQueue(subject, serviceQueue, sizeof(serviceQueue))) {
      setError(KinopioError::Capacity, "service queue overflow");
      return false;
    }
    effectiveQueue = serviceQueue;
  }

  uint16_t sid = 0;
  if (!allocateService(subject, effectiveQueue, callback, userData, sid)) {
    setError(KinopioError::Capacity, "service capacity reached");
    return false;
  }

  if (_config.performanceMode) {
    if (_started && !enqueueSubscribeCommand(subject, effectiveQueue, sid)) {
      lock();
      for (uint8_t index = 0; index < _config.maxServices; ++index) {
        if (_services[index].used && _services[index].sid == sid) {
          _services[index] = ServiceEntry();
          break;
        }
      }
      unlock();
      setError(KinopioError::Capacity, "outbound queue full");
      return false;
    }
    return true;
  }

  if (connected() && !_session.sendSub(subject, sid, effectiveQueue, _config.commandTimeoutMs)) {
    lock();
    for (uint8_t index = 0; index < _config.maxServices; ++index) {
      if (_services[index].used && _services[index].sid == sid) {
        _services[index] = ServiceEntry();
        break;
      }
    }
    unlock();
    setError(KinopioError::Network, "service SUB failed");
    _session.disconnect();
    lock();
    _state = KinopioConnectionState::WaitingReconnect;
    _clientConnected = false;
    _outstandingPings = 0;
    unlock();
    return false;
  }
  return true;
}

bool KinopioRuntime::replyJson(const char* replyTo, const char* json, size_t length) {
  return publishJson(replyTo, json, length, nullptr);
}

bool KinopioRuntime::ensureConnected() {
  if (!_started) {
    setError(KinopioError::State, "begin not called");
    return false;
  }
  if (connectionStateConnected()) {
    return true;
  }
  if (_config.performanceMode) {
    return false;
  }
  return reconnectNow();
}

bool KinopioRuntime::reconnectNow() {
  lock();
  _state = KinopioConnectionState::Connecting;
  _lastConnectAttemptMs = KinopioTimeSource::nowMs();
  unlock();

  if (!_session.connect(_host, _port, _config, _authProvider, _error)) {
    lock();
    _state = KinopioConnectionState::WaitingReconnect;
    _clientConnected = false;
    unlock();
    return false;
  }

  lock();
  _state = KinopioConnectionState::Connected;
  _clientConnected = true;
  _lastPingMs = KinopioTimeSource::nowMs();
  _outstandingPings = 0;
  unlock();

  if (!restoreBindings()) {
    _session.disconnect();
    lock();
    _state = KinopioConnectionState::WaitingReconnect;
    _clientConnected = false;
    _outstandingPings = 0;
    unlock();
    return false;
  }

  clearBindingCommandsAfterRestore();
  return true;
}

bool KinopioRuntime::restoreBindings() {
  for (uint8_t index = 0; index < _config.maxSubscriptions; ++index) {
    SubscriptionEntry entry;
    lock();
    entry = _subscriptions[index];
    unlock();
    if (entry.used && !_session.sendSub(entry.subject, entry.sid, entry.queue[0] == '\0' ? nullptr : entry.queue, _config.commandTimeoutMs)) {
      setError(KinopioError::Network, "restore sub failed");
      return false;
    }
  }

  for (uint8_t index = 0; index < _config.maxServices; ++index) {
    ServiceEntry entry;
    lock();
    entry = _services[index];
    unlock();
    if (entry.used && !_session.sendSub(entry.subject, entry.sid, entry.queue, _config.commandTimeoutMs)) {
      setError(KinopioError::Network, "restore service failed");
      return false;
    }
  }

  for (uint8_t index = 0; index < _config.maxRequests; ++index) {
    RequestEntry entry;
    lock();
    entry = _requests[index];
    unlock();
    if (entry.used && !_session.sendSub(entry.inbox, entry.sid, nullptr, _config.commandTimeoutMs)) {
      setError(KinopioError::Network, "restore request failed");
      return false;
    }
  }

  return true;
}

void KinopioRuntime::networkTick() {
  if (!_started) {
    return;
  }

  const uint32_t now = KinopioTimeSource::nowMs();
  if (!connectionStateConnected()) {
    bool shouldReconnect = false;
    lock();
    shouldReconnect = _state != KinopioConnectionState::Connecting &&
                      static_cast<uint32_t>(now - _lastConnectAttemptMs) >= _config.reconnectDelayMs;
    unlock();
    if (shouldReconnect) {
      reconnectNow();
    }
    cleanupTimedOutRequests(now);
    return;
  }

  processOutboundQueue();

  NatsMessageFrame frame;
  uint8_t iterations = 0;
  while (iterations < 8 && inboundQueueHasCapacity() && _session.poll(frame, _config.commandTimeoutMs)) {
    dispatchFrame(frame);
    ++iterations;
  }

  cleanupTimedOutRequests(now);

  if (_config.pingIntervalMs == 0) {
    return;
  }

  bool pingDue = false;
  lock();
  pingDue = static_cast<uint32_t>(now - _lastPingMs) >= _config.pingIntervalMs;
  unlock();
  if (!pingDue) {
    return;
  }

  if (_session.sendPing(_config.commandTimeoutMs)) {
    bool exceeded = false;
    lock();
    _lastPingMs = now;
    ++_outstandingPings;
    exceeded = _outstandingPings > _config.maxOutstandingPings;
    unlock();
    if (exceeded) {
      _session.disconnect();
      lock();
      _state = KinopioConnectionState::WaitingReconnect;
      _clientConnected = false;
      _outstandingPings = 0;
      unlock();
    }
    return;
  }

  _session.disconnect();
  lock();
  _state = KinopioConnectionState::WaitingReconnect;
  _clientConnected = false;
  _outstandingPings = 0;
  unlock();
}

bool KinopioRuntime::processOutboundQueue() {
  for (uint8_t processed = 0; processed < 4; ++processed) {
    OutboundQueueEntry entry;
    if (!copyOutboundHead(entry)) {
      return true;
    }

    if (entry.kind == OutboundCommandKind::Publish && entry.sid != 0 &&
        !requestStillPending(entry.sid, entry.replyTo)) {
      popOutboundHead();
      continue;
    }
    if (entry.kind == OutboundCommandKind::Subscribe &&
        !bindingStillPresent(entry.sid, entry.subject, entry.queue)) {
      popOutboundHead();
      continue;
    }

    bool sent = false;
    switch (entry.kind) {
      case OutboundCommandKind::Publish:
        sent = _session.sendPub(entry.subject,
                                entry.replyTo[0] == '\0' ? nullptr : entry.replyTo,
                                entry.payload,
                                entry.payloadLength,
                                _config.commandTimeoutMs);
        break;
      case OutboundCommandKind::Subscribe:
        sent = _session.sendSub(entry.subject,
                                entry.sid,
                                entry.queue[0] == '\0' ? nullptr : entry.queue,
                                _config.commandTimeoutMs);
        break;
      case OutboundCommandKind::Unsubscribe:
        sent = _session.sendUnsub(entry.sid, _config.commandTimeoutMs);
        break;
    }

    if (sent) {
      popOutboundHead();
      continue;
    }

    switch (entry.kind) {
      case OutboundCommandKind::Publish:
        setError(KinopioError::Network, "publish failed");
        break;
      case OutboundCommandKind::Subscribe:
        setError(KinopioError::Network, "SUB failed");
        break;
      case OutboundCommandKind::Unsubscribe:
        setError(KinopioError::Network, "UNSUB failed");
        break;
    }
    _session.disconnect();
    lock();
    _state = KinopioConnectionState::WaitingReconnect;
    _clientConnected = false;
    _outstandingPings = 0;
    unlock();
    return false;
  }

  return true;
}

void KinopioRuntime::clearBindingCommandsAfterRestore() {
  lock();
  const uint8_t originalCount = _outboundCount;
  for (uint8_t processed = 0; processed < originalCount; ++processed) {
    OutboundQueueEntry entry = _outboundQueue[_outboundHead];
    _outboundQueue[_outboundHead] = OutboundQueueEntry();
    _outboundHead = static_cast<uint8_t>((_outboundHead + 1) % kOutboundQueueCapacity);
    --_outboundCount;

    if (!entry.used || entry.kind != OutboundCommandKind::Publish) {
      continue;
    }
    _outboundQueue[_outboundTail] = entry;
    _outboundTail = static_cast<uint8_t>((_outboundTail + 1) % kOutboundQueueCapacity);
    ++_outboundCount;
  }
  unlock();
}

bool KinopioRuntime::requestStillPending(uint16_t sid, const char* inbox) const {
  bool found = false;
  const_cast<KinopioRuntime*>(this)->lock();
  for (uint8_t index = 0; index < _config.maxRequests; ++index) {
    if (_requests[index].used &&
        _requests[index].sid == sid &&
        strcmp(_requests[index].inbox, inbox == nullptr ? "" : inbox) == 0) {
      found = true;
      break;
    }
  }
  const_cast<KinopioRuntime*>(this)->unlock();
  return found;
}

bool KinopioRuntime::bindingStillPresent(uint16_t sid, const char* subject, const char* queue) const {
  bool found = false;
  const char* expectedQueue = queue == nullptr ? "" : queue;

  const_cast<KinopioRuntime*>(this)->lock();
  for (uint8_t index = 0; index < _config.maxSubscriptions; ++index) {
    if (_subscriptions[index].used &&
        _subscriptions[index].sid == sid &&
        strcmp(_subscriptions[index].subject, subject) == 0 &&
        strcmp(_subscriptions[index].queue, expectedQueue) == 0) {
      found = true;
      break;
    }
  }
  if (!found) {
    for (uint8_t index = 0; index < _config.maxServices; ++index) {
      if (_services[index].used &&
          _services[index].sid == sid &&
          strcmp(_services[index].subject, subject) == 0 &&
          strcmp(_services[index].queue, expectedQueue) == 0) {
        found = true;
        break;
      }
    }
  }
  if (!found) {
    for (uint8_t index = 0; index < _config.maxRequests; ++index) {
      if (_requests[index].used &&
          _requests[index].sid == sid &&
          strcmp(_requests[index].inbox, subject) == 0) {
        found = true;
        break;
      }
    }
  }
  const_cast<KinopioRuntime*>(this)->unlock();
  return found;
}

bool KinopioRuntime::allocateSubscription(const char* subject,
                                          const char* queue,
                                          KinopioMessageCallback callback,
                                          void* userData,
                                          uint16_t& sidOut) {
  lock();
  sidOut = _nextSid++;
  const bool added = _subscriptionRegistry.add(_config.maxSubscriptions, _subscriptions, sidOut, subject, queue, callback, userData);
  unlock();
  return added;
}

bool KinopioRuntime::allocateRequest(const char* inbox,
                                     KinopioReplyCallback callback,
                                     void* userData,
                                     uint32_t deadlineMs,
                                     uint16_t& sidOut) {
  lock();
  for (uint8_t index = 0; index < _config.maxRequests; ++index) {
    if (_requests[index].used) {
      continue;
    }
    _requests[index].used = true;
    _requests[index].sid = _nextSid++;
    _requests[index].deadlineMs = deadlineMs;
    strncpy(_requests[index].inbox, inbox, sizeof(_requests[index].inbox) - 1);
    _requests[index].inbox[sizeof(_requests[index].inbox) - 1] = '\0';
    _requests[index].callback = callback;
    _requests[index].userData = userData;
    sidOut = _requests[index].sid;
    unlock();
    return true;
  }
  unlock();
  return false;
}

bool KinopioRuntime::allocateService(const char* subject,
                                     const char* queue,
                                     KinopioServiceCallback callback,
                                     void* userData,
                                     uint16_t& sidOut) {
  lock();
  for (uint8_t index = 0; index < _config.maxServices; ++index) {
    if (_services[index].used) {
      continue;
    }
    _services[index].used = true;
    _services[index].sid = _nextSid++;
    strncpy(_services[index].subject, subject, sizeof(_services[index].subject) - 1);
    _services[index].subject[sizeof(_services[index].subject) - 1] = '\0';
    strncpy(_services[index].queue, queue, sizeof(_services[index].queue) - 1);
    _services[index].queue[sizeof(_services[index].queue) - 1] = '\0';
    _services[index].callback = callback;
    _services[index].userData = userData;
    sidOut = _services[index].sid;
    unlock();
    return true;
  }
  unlock();
  return false;
}

bool KinopioRuntime::enqueueSubscriptionCallback(KinopioMessageCallback callback, void* userData, const NatsMessageFrame& frame) {
  lock();
  if (_inboundCount >= kInboundQueueCapacity) {
    unlock();
    return false;
  }
  InboundQueueEntry& entry = _inboundQueue[_inboundTail];
  entry = InboundQueueEntry();
  entry.used = true;
  entry.kind = InboundQueueKind::Subscription;
  entry.messageCallback = callback;
  entry.userData = userData;
  strncpy(entry.subject, frame.subject, sizeof(entry.subject) - 1);
  entry.subject[sizeof(entry.subject) - 1] = '\0';
  strncpy(entry.replyTo, frame.replyTo, sizeof(entry.replyTo) - 1);
  entry.replyTo[sizeof(entry.replyTo) - 1] = '\0';
  entry.payloadLength = frame.payloadLength;
  memcpy(entry.payload, frame.payload, frame.payloadLength);
  entry.payload[frame.payloadLength] = '\0';
  _inboundTail = static_cast<uint8_t>((_inboundTail + 1) % kInboundQueueCapacity);
  ++_inboundCount;
  unlock();
  return true;
}

bool KinopioRuntime::enqueueReplyCallback(KinopioReplyCallback callback, void* userData, const NatsMessageFrame& frame) {
  lock();
  if (_inboundCount >= kInboundQueueCapacity) {
    unlock();
    return false;
  }
  InboundQueueEntry& entry = _inboundQueue[_inboundTail];
  entry = InboundQueueEntry();
  entry.used = true;
  entry.kind = InboundQueueKind::Reply;
  entry.replyCallback = callback;
  entry.userData = userData;
  strncpy(entry.subject, frame.subject, sizeof(entry.subject) - 1);
  entry.subject[sizeof(entry.subject) - 1] = '\0';
  strncpy(entry.replyTo, frame.replyTo, sizeof(entry.replyTo) - 1);
  entry.replyTo[sizeof(entry.replyTo) - 1] = '\0';
  entry.payloadLength = frame.payloadLength;
  memcpy(entry.payload, frame.payload, frame.payloadLength);
  entry.payload[frame.payloadLength] = '\0';
  _inboundTail = static_cast<uint8_t>((_inboundTail + 1) % kInboundQueueCapacity);
  ++_inboundCount;
  unlock();
  return true;
}

bool KinopioRuntime::enqueueServiceCallback(KinopioServiceCallback callback, void* userData, const NatsMessageFrame& frame) {
  lock();
  if (_inboundCount >= kInboundQueueCapacity) {
    unlock();
    return false;
  }
  InboundQueueEntry& entry = _inboundQueue[_inboundTail];
  entry = InboundQueueEntry();
  entry.used = true;
  entry.kind = InboundQueueKind::Service;
  entry.serviceCallback = callback;
  entry.userData = userData;
  strncpy(entry.subject, frame.subject, sizeof(entry.subject) - 1);
  entry.subject[sizeof(entry.subject) - 1] = '\0';
  strncpy(entry.replyTo, frame.replyTo, sizeof(entry.replyTo) - 1);
  entry.replyTo[sizeof(entry.replyTo) - 1] = '\0';
  entry.payloadLength = frame.payloadLength;
  memcpy(entry.payload, frame.payload, frame.payloadLength);
  entry.payload[frame.payloadLength] = '\0';
  _inboundTail = static_cast<uint8_t>((_inboundTail + 1) % kInboundQueueCapacity);
  ++_inboundCount;
  unlock();
  return true;
}

bool KinopioRuntime::enqueuePublishCommand(const char* subject,
                                           const char* replyTo,
                                           const char* json,
                                           size_t length,
                                           uint16_t sid) {
  lock();
  if (_outboundCount >= kOutboundQueueCapacity) {
    unlock();
    return false;
  }
  OutboundQueueEntry& entry = _outboundQueue[_outboundTail];
  entry = OutboundQueueEntry();
  entry.used = true;
  entry.kind = OutboundCommandKind::Publish;
  entry.sid = sid;
  entry.payloadLength = static_cast<uint16_t>(length);
  strncpy(entry.subject, subject, sizeof(entry.subject) - 1);
  entry.subject[sizeof(entry.subject) - 1] = '\0';
  if (replyTo != nullptr) {
    strncpy(entry.replyTo, replyTo, sizeof(entry.replyTo) - 1);
    entry.replyTo[sizeof(entry.replyTo) - 1] = '\0';
  }
  memcpy(entry.payload, json, length);
  entry.payload[length] = '\0';
  _outboundTail = static_cast<uint8_t>((_outboundTail + 1) % kOutboundQueueCapacity);
  ++_outboundCount;
  unlock();
  return true;
}

bool KinopioRuntime::enqueueSubscribeCommand(const char* subject, const char* queue, uint16_t sid) {
  lock();
  if (_outboundCount >= kOutboundQueueCapacity) {
    unlock();
    return false;
  }
  OutboundQueueEntry& entry = _outboundQueue[_outboundTail];
  entry = OutboundQueueEntry();
  entry.used = true;
  entry.kind = OutboundCommandKind::Subscribe;
  entry.sid = sid;
  strncpy(entry.subject, subject, sizeof(entry.subject) - 1);
  entry.subject[sizeof(entry.subject) - 1] = '\0';
  if (queue != nullptr) {
    strncpy(entry.queue, queue, sizeof(entry.queue) - 1);
    entry.queue[sizeof(entry.queue) - 1] = '\0';
  }
  _outboundTail = static_cast<uint8_t>((_outboundTail + 1) % kOutboundQueueCapacity);
  ++_outboundCount;
  unlock();
  return true;
}

bool KinopioRuntime::enqueueUnsubscribeCommand(uint16_t sid) {
  lock();
  if (_outboundCount >= kOutboundQueueCapacity) {
    unlock();
    return false;
  }
  OutboundQueueEntry& entry = _outboundQueue[_outboundTail];
  entry = OutboundQueueEntry();
  entry.used = true;
  entry.kind = OutboundCommandKind::Unsubscribe;
  entry.sid = sid;
  _outboundTail = static_cast<uint8_t>((_outboundTail + 1) % kOutboundQueueCapacity);
  ++_outboundCount;
  unlock();
  return true;
}

bool KinopioRuntime::copyOutboundHead(OutboundQueueEntry& entry) const {
  bool hasEntry = false;
  const_cast<KinopioRuntime*>(this)->lock();
  if (_outboundCount > 0) {
    entry = _outboundQueue[_outboundHead];
    hasEntry = entry.used;
  }
  const_cast<KinopioRuntime*>(this)->unlock();
  return hasEntry;
}

void KinopioRuntime::popOutboundHead() {
  lock();
  if (_outboundCount == 0) {
    unlock();
    return;
  }
  _outboundQueue[_outboundHead] = OutboundQueueEntry();
  _outboundHead = static_cast<uint8_t>((_outboundHead + 1) % kOutboundQueueCapacity);
  --_outboundCount;
  unlock();
}

bool KinopioRuntime::inboundQueueHasCapacity() const {
  bool hasCapacity = false;
  const_cast<KinopioRuntime*>(this)->lock();
  hasCapacity = _inboundCount < kInboundQueueCapacity;
  const_cast<KinopioRuntime*>(this)->unlock();
  return hasCapacity;
}

void KinopioRuntime::cleanupTimedOutRequests(uint32_t now) {
  for (uint8_t index = 0; index < _config.maxRequests; ++index) {
    uint16_t sid = 0;
    bool expired = false;

    lock();
    if (_requests[index].used && KinopioTimeSource::expired(now, _requests[index].deadlineMs)) {
      sid = _requests[index].sid;
      _requests[index] = RequestEntry();
      expired = true;
    }
    unlock();

    if (!expired || !connectionStateConnected()) {
      continue;
    }
    _session.sendUnsub(sid, _config.commandTimeoutMs);
  }
}

void KinopioRuntime::dispatchFrame(const NatsMessageFrame& frame) {
  if (frame.op == NatsOp::Ping) {
    if (!_session.sendPong(_config.commandTimeoutMs)) {
      _session.disconnect();
      lock();
      _state = KinopioConnectionState::WaitingReconnect;
      _clientConnected = false;
      _outstandingPings = 0;
      unlock();
    }
    return;
  }
  if (frame.op == NatsOp::Pong) {
    lock();
    _outstandingPings = 0;
    unlock();
    return;
  }
  if (frame.op == NatsOp::Error) {
    setError(KinopioError::Protocol, frame.errorText);
    _session.disconnect();
    lock();
    _state = KinopioConnectionState::WaitingReconnect;
    _clientConnected = false;
    _outstandingPings = 0;
    unlock();
    return;
  }
  if (frame.op != NatsOp::Message) {
    return;
  }

  KinopioReplyCallback replyCallback = nullptr;
  void* replyUserData = nullptr;
  uint16_t replySid = 0;
  bool replyMatched = false;

  KinopioServiceCallback serviceCallbacks[8] = {nullptr};
  void* serviceUserData[8] = {nullptr};
  uint8_t serviceCount = 0;

  KinopioMessageCallback messageCallbacks[16] = {nullptr};
  void* messageUserData[16] = {nullptr};
  uint8_t messageCount = 0;

  lock();
  for (uint8_t index = 0; index < _config.maxRequests; ++index) {
    if (_requests[index].used && strcmp(_requests[index].inbox, frame.subject) == 0) {
      replyCallback = _requests[index].callback;
      replyUserData = _requests[index].userData;
      replySid = _requests[index].sid;
      _requests[index] = RequestEntry();
      replyMatched = true;
      break;
    }
  }

  for (uint8_t index = 0; index < _config.maxServices; ++index) {
    if (_services[index].used &&
        strcmp(_services[index].subject, frame.subject) == 0 &&
        frame.replyTo[0] != '\0' &&
        serviceCount < _config.maxServices) {
      serviceCallbacks[serviceCount] = _services[index].callback;
      serviceUserData[serviceCount] = _services[index].userData;
      ++serviceCount;
    }
  }

  for (uint8_t index = 0; index < _config.maxSubscriptions; ++index) {
    if (_subscriptions[index].used &&
        strcmp(_subscriptions[index].subject, frame.subject) == 0 &&
        _subscriptions[index].callback != nullptr &&
        messageCount < _config.maxSubscriptions) {
      messageCallbacks[messageCount] = _subscriptions[index].callback;
      messageUserData[messageCount] = _subscriptions[index].userData;
      ++messageCount;
    }
  }
  unlock();

  if (replyMatched) {
    if (replyCallback != nullptr && !enqueueReplyCallback(replyCallback, replyUserData, frame)) {
      setError(KinopioError::Capacity, "inbound queue full");
    }
    if (connectionStateConnected()) {
      _session.sendUnsub(replySid, _config.commandTimeoutMs);
    }
    return;
  }

  for (uint8_t index = 0; index < serviceCount; ++index) {
    if (!enqueueServiceCallback(serviceCallbacks[index], serviceUserData[index], frame)) {
      setError(KinopioError::Capacity, "inbound queue full");
    }
  }

  for (uint8_t index = 0; index < messageCount; ++index) {
    if (!enqueueSubscriptionCallback(messageCallbacks[index], messageUserData[index], frame)) {
      setError(KinopioError::Capacity, "inbound queue full");
    }
  }
}

void KinopioRuntime::drainInboundQueue() {
  while (true) {
    InboundQueueEntry entry;
    bool hasEntry = false;

    lock();
    if (_inboundCount > 0) {
      entry = _inboundQueue[_inboundHead];
      _inboundQueue[_inboundHead] = InboundQueueEntry();
      _inboundHead = static_cast<uint8_t>((_inboundHead + 1) % kInboundQueueCapacity);
      --_inboundCount;
      hasEntry = entry.used;
    }
    unlock();

    if (!hasEntry) {
      return;
    }

    KinopioMessageView view;
    view.subject = entry.subject;
    view.subjectLength = strlen(entry.subject);
    view.replyTo = entry.replyTo[0] == '\0' ? nullptr : entry.replyTo;
    view.replyToLength = entry.replyTo[0] == '\0' ? 0 : strlen(entry.replyTo);
    view.payload = entry.payload;
    view.payloadLength = entry.payloadLength;

    switch (entry.kind) {
      case InboundQueueKind::Subscription:
        if (entry.messageCallback != nullptr) {
          entry.messageCallback(view, entry.userData);
        }
        break;
      case InboundQueueKind::Reply:
        if (entry.replyCallback != nullptr) {
          entry.replyCallback(view, entry.userData);
        }
        break;
      case InboundQueueKind::Service:
        if (entry.serviceCallback != nullptr && entry.replyTo[0] != '\0') {
          KinopioResponder responder(this, entry.replyTo);
          entry.serviceCallback(view, responder, entry.userData);
        }
        break;
    }
  }
}

void KinopioRuntime::setError(KinopioError code, const char* message) {
  lock();
  _error.code = code;
  strncpy(_error.message, message == nullptr ? "" : message, sizeof(_error.message) - 1);
  _error.message[sizeof(_error.message) - 1] = '\0';
  unlock();
}

bool KinopioRuntime::validateJsonPayload(const char* json, size_t length) {
  if (json == nullptr) {
    setError(KinopioError::InvalidArgument, "payload missing");
    return false;
  }
  if (length > KINOPIO_MAX_PAYLOAD_LENGTH) {
    setError(KinopioError::Capacity, "payload too large");
    return false;
  }
  if (_config.validateJson && !KinopioSubjectValidation::isLikelyJson(json, length)) {
    setError(KinopioError::Json, "payload must be JSON text");
    return false;
  }
  return true;
}

bool KinopioRuntime::startIoTask() {
#if defined(ESP32) && __has_include(<freertos/FreeRTOS.h>) && __has_include(<freertos/task.h>)
  if (_taskRunner.running()) {
    return true;
  }
  const BaseType_t taskCore = _config.ioTaskCore < 0 ? tskNO_AFFINITY : static_cast<BaseType_t>(_config.ioTaskCore);
  if (_taskRunner.begin("KinopioIo",
                        _config.ioTaskStackWords,
                        _config.ioTaskPriority,
                        taskCore,
                        &KinopioRuntime::ioTaskStep,
                        this)) {
    return true;
  }
  setError(KinopioError::State, "failed to start io task");
  return false;
#else
  setError(KinopioError::Unsupported, "performance mode requires ESP32 FreeRTOS");
  return false;
#endif
}

void KinopioRuntime::stopIoTask() {
  _taskRunner.stop();
}

bool KinopioRuntime::waitForInitialConnect() {
  const uint32_t deadline = KinopioTimeSource::nowMs() + _config.connectTimeoutMs + _config.reconnectDelayMs + 250;
  while (!KinopioTimeSource::expired(KinopioTimeSource::nowMs(), deadline)) {
    if (connectionStateConnected()) {
      return true;
    }
    delay(1);
  }
  return connectionStateConnected();
}

bool KinopioRuntime::connectionStateConnected() const {
  bool connectedNow = false;
  const_cast<KinopioRuntime*>(this)->lock();
  connectedNow = _state == KinopioConnectionState::Connected && _clientConnected;
  const_cast<KinopioRuntime*>(this)->unlock();
  return connectedNow;
}

void KinopioRuntime::ioTaskStep(void* userData) {
  KinopioRuntime* runtime = static_cast<KinopioRuntime*>(userData);
  if (runtime == nullptr) {
    return;
  }
  runtime->networkTick();
  if (runtime->_config.ioTaskDelayMs > 1) {
    vTaskDelay(pdMS_TO_TICKS(runtime->_config.ioTaskDelayMs - 1));
  }
}

void KinopioRuntime::lock() {
#if defined(ESP32) && __has_include(<freertos/FreeRTOS.h>)
  taskENTER_CRITICAL(&_lockMux);
#endif
}

void KinopioRuntime::unlock() {
#if defined(ESP32) && __has_include(<freertos/FreeRTOS.h>)
  taskEXIT_CRITICAL(&_lockMux);
#endif
}
