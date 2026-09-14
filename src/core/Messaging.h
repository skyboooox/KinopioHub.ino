#pragma once
#include <ArduinoJson.h>
#include <functional>
#include <memory>
#include <string>
#include <vector>
namespace kinopio {
class NatsTransport;
class Messaging;
struct MessageLimits {
  size_t subscriptions = 16, requests = 4, pendingMessages = 16,
         pendingBytes = 16384, payloadBytes = 1024;
};
struct RequestOptions { uint32_t timeout = 3000; };
struct MessageStatus {
  bool ready = false, closed = false, draining = false;
  size_t pendingMessages = 0, pendingBytes = 0, inFlightHandlers = 0,
         droppedMessages = 0;
  size_t maxMessages = 0, maxBytes = 0, subscriptions = 0, pendingRequests = 0;
  std::string error;
};
struct MessageSubscriptionState;
struct MessageRequestState;
struct MessageCompletionState;
class Completion {
  friend class Messaging;
  friend class MessageContext;
  std::weak_ptr<Messaging> owner_;
  std::shared_ptr<MessageCompletionState> state_;
public:
  Completion() = default;
  bool complete(JsonVariantConst value);
  template<class T> bool complete(const T& value) {
    JsonDocument d; d.set(value); return !d.overflowed() && complete(d.as<JsonVariantConst>());
  }
  bool complete() { JsonDocument d; return complete(d.as<JsonVariantConst>()); }
  bool fail();
  bool pending() const;
};
class MessageContext {
  friend class Messaging;
  std::weak_ptr<Messaging> owner_;
  std::shared_ptr<MessageCompletionState> state_;
public:
  std::string topic;
  bool reply(JsonVariantConst value);
  template<class T> bool reply(const T& value) {
    JsonDocument d; d.set(value); return !d.overflowed() && reply(d.as<JsonVariantConst>());
  }
  Completion defer();
};
// HandlerContext deliberately has no manual reply operation.
class HandlerContext {
  friend class Messaging;
  MessageContext context_;
public:
  const std::string& topic() const { return context_.topic; }
  Completion defer() { return context_.defer(); }
};
using MessageHandler = std::function<void(JsonVariantConst, MessageContext&)>;
using AutoHandler = std::function<JsonDocument(JsonVariantConst, HandlerContext&)>;
using ReplyHandler = std::function<void(JsonVariantConst, const std::string&)>;
using DrainHandler = std::function<void(const std::string&)>;
class Subscription {
  friend class Messaging;
  std::weak_ptr<Messaging> owner_;
  std::shared_ptr<MessageSubscriptionState> state_;
public:
  Subscription() = default;
  bool unsubscribe();
  MessageStatus status() const;
  explicit operator bool() const { return bool(state_); }
};
class Request {
  friend class Messaging;
  std::weak_ptr<Messaging> owner_;
  std::shared_ptr<MessageRequestState> state_;
public:
  Request() = default;
  bool cancel();
  bool pending() const;
  explicit operator bool() const { return bool(state_); }
};
class Messaging : public std::enable_shared_from_this<Messaging> {
  struct Impl;
  std::unique_ptr<Impl> impl_;
public:
  Messaging(NatsTransport&, std::string ns, MessageLimits);
  ~Messaging();
  bool publish(const std::string&, JsonVariantConst);
  Subscription subscribe(const std::string&, MessageHandler, AutoHandler);
  Request request(const std::string&, JsonVariantConst, ReplyHandler, const RequestOptions&);
  void loop();
  void disconnected();
  void close();
  bool drain(DrainHandler, uint32_t);
  bool draining() const;
  bool drained() const;
  std::string drainError() const;
  bool inHandler() const;
  std::string error() const;
  MessageStatus status() const;
  bool unsubscribe(const std::shared_ptr<MessageSubscriptionState>&);
  bool cancel(const std::shared_ptr<MessageRequestState>&);
  bool reply(const std::shared_ptr<MessageCompletionState>&, JsonVariantConst);
  bool fail(const std::shared_ptr<MessageCompletionState>&);
};
} // namespace kinopio
