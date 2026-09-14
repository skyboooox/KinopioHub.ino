#pragma once
#include "core/Memory.h"
#include "core/Messaging.h"
#include <set>
#include "transport/NatsTransport.h"
#include <ArduinoJson.h>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>
namespace kinopio {
static constexpr const char *VERSION = "3.0.0";
struct Config {
  MessageLimits messaging;
  std::string server, group = "default", token, user, password, caCertificate;
  std::vector<std::string> upstreams;
  bool tlsFirst = true;
  size_t maxVariables = 32, maxMemoryBytes = 65536, maxValueBytes = 8192,
         maxMessageBytes = 16384;
  uint32_t healthInterval = 5000, peerTimeout = 2400, syncInterval = 15000;
};
class Hub;
class Discovery;
class Variable {
  friend class Hub;
  Hub *hub_ = nullptr;
  std::string name_;
  std::weak_ptr<int> lifetime_;
  bool valid() const { return hub_ && !lifetime_.expired(); }
  Variable(Hub *h, std::string n);

public:
  Variable() = default;
  template <class T> bool set(const T &v) {
    JsonDocument d;
    d.set(v);
    return !d.overflowed() && setValue(d.as<JsonVariantConst>());
  }
  bool setValue(JsonVariantConst value);
  bool setJson(const std::string &json);
  bool erase();
  JsonDocument value() const;
  JsonDocument get() const { return value(); }
  JsonDocument get(JsonVariantConst fallback) const;
  template<class T> JsonDocument get(const T& fallback) const {
    JsonDocument d; d.set(fallback); return get(d.as<JsonVariantConst>());
  }
  size_t watchValue(std::function<void(JsonVariantConst)> callback);
  bool publish(JsonVariantConst value);
  template<class T> bool publish(const T& value) {
    JsonDocument d; d.set(value); return !d.overflowed() && publish(d.as<JsonVariantConst>());
  }
  template<class T> bool pub(const T& value) { return publish(value); }
  Subscription subscribe(MessageHandler handler);
  Subscription subscribe(std::function<void(JsonVariantConst)> handler) {
    return subscribe([handler](JsonVariantConst data, MessageContext&) {handler(data);});
  }
  template<class F> Subscription sub(F handler) { return subscribe(handler); }
  Subscription handle(AutoHandler handler);
  Subscription handle(std::function<JsonDocument(JsonVariantConst)> handler) {
    return handle([handler](JsonVariantConst data, HandlerContext&) {return handler(data);});
  }
  Request request(JsonVariantConst value, ReplyHandler onReply, const RequestOptions& options = {});
  Request request(ReplyHandler onReply, const RequestOptions& options = {}) {
    JsonDocument d; return request(d.as<JsonVariantConst>(),std::move(onReply),options);
  }
  template<class T> Request request(const T& value, ReplyHandler onReply, const RequestOptions& options = {}) {
    JsonDocument d; d.set(value); return request(d.as<JsonVariantConst>(),std::move(onReply),options);
  }
  template<class... Args> Request req(Args&&... args) { return request(std::forward<Args>(args)...); }
  bool exists() const;
  bool pending() const;
  std::string versionCounter() const;
  std::string versionWriter() const;
  size_t watch(std::function<void(const Variable &)> callback);
  void unwatch(size_t id);
};
class Hub {
  friend class Variable;
  std::shared_ptr<int> lifetime_ = std::make_shared<int>(0);
  struct Record {
    JsonDocument data;
    bool pending = false;
    size_t bytes = 0;
  };
  struct Watch {
    size_t id;
    std::function<void(const Variable &)> callback;
  };
  Memory allocator_;
  Config config_;
  mutable std::string namespace_;
  mutable bool namespaceInitialized_ = false;
  NatsTransport transport_;
  std::shared_ptr<Messaging> messaging_;
  std::set<std::string> references_;
  uint64_t stateReceipt_ = 0, subscriptionReceipt_ = 0;
  uint32_t stateDeadline_ = 0, subscriptionDeadline_ = 0;
  std::vector<std::pair<std::string,std::string>> stateSent_;
  bool draining_ = false;
  uint32_t drainDeadline_ = 0;
  DrainHandler drainHandler_;
  void progressPending();
  std::unique_ptr<Discovery> discovery_;
  std::map<std::string, Record> records_;
  std::map<std::string, std::vector<Watch>> watches_;
  std::map<std::string, uint32_t> syncRequests_;
  struct Snapshot {
    std::string reply, after;
  };
  std::map<std::string, Snapshot> snapshots_;
  std::string base_, id_, clock_ = "0", server_, error_, transportError_;
  bool open_ = false, paused_ = false, wasConnected_ = false;
  uint32_t started_ = 0, lastHealth_ = 0, lastSync_ = 0, generation_ = 0;
  size_t watchId_ = 0, memory_ = 0;
  bool write(const Variable &, JsonVariantConst, bool);
  bool accept(JsonVariantConst, bool);
  void receive(const std::string &, const std::string &, const std::string &);
  bool publish(const std::string &, JsonVariantConst,
               const std::string &reply = "");
  bool connectTo(const std::string &);
  JsonDocument healthStatus() const;
  void report();
  void requestSync();
  void sendSnapshots();
  bool flushPending(uint32_t timeout, size_t maxBatches);
  void emit(const std::string &);
  std::string key(const Variable &) const;
  const Record *record(const Variable &) const;

public:
  Hub();
  explicit Hub(const std::string &namespaceName);
  const std::string &namespaceName() const;
  ~Hub();
  Hub(const Hub &) = delete;
  Hub &operator=(const Hub &) = delete;
  bool begin(const Config &config = Config());
  void loop();
  void close();
  void disconnect();
  void reconnect();
  bool connected() const {
    return open_ && !paused_ && wasConnected_ && transport_.connected();
  }
  bool flush(uint32_t timeoutMs = 5000);
  bool drain(DrainHandler onComplete = {}, uint32_t timeoutMs = 5000);
  JsonDocument status() const;
  std::string lastError() const {
    if (!transportError_.empty()) return transportError_;
    if (messaging_ && !messaging_->error().empty()) return messaging_->error();
    return error_;
  }
  Variable var(const std::string &name);
};
} // namespace kinopio
