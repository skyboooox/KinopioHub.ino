#pragma once
#include "core/Memory.h"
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
  std::string namespaceName = "default", name = "esp32", server,
              group = "default", token, user, password, caCertificate;
  std::vector<std::string> upstreams;
  bool tlsFirst = true;
  size_t maxVariables = 128, maxMemoryBytes = 65536, maxValueBytes = 8192,
         maxMessageBytes = 16384, maxInstances = 32;
  uint32_t healthInterval = 5000, peerTimeout = 2400, syncInterval = 15000;
};
class Hub;
class Discovery;
class Variable {
  friend class Hub;
  friend class Scope;
  Hub *hub_ = nullptr;
  std::string scope_, name_;
  std::weak_ptr<int> lifetime_;
  bool valid() const { return hub_ && !lifetime_.expired(); }
  Variable(Hub *h, std::string s, std::string n);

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
  bool exists() const;
  bool pending() const;
  std::string versionCounter() const;
  std::string versionWriter() const;
  size_t watch(std::function<void(const Variable &)> callback);
  void unwatch(size_t id);
};
class Scope {
  friend class Hub;
  Hub *hub_;
  std::string name_;
  std::weak_ptr<int> lifetime_;
  Scope(Hub *h, std::string n);

public:
  Variable var(const std::string &name) {
    return Variable(lifetime_.expired() ? nullptr : hub_, name_, name);
  }
};
class Hub {
  friend class Variable;
  friend class Scope;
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
  NatsTransport transport_;
  std::unique_ptr<Discovery> discovery_;
  std::map<std::string, Record> records_;
  std::map<std::string, std::vector<Watch>> watches_;
  struct Report {
    JsonDocument data;
    uint32_t seen, interval;
  };
  std::map<std::string, Report> reports_;
  std::map<std::string, uint32_t> syncRequests_;
  struct Snapshot {
    std::string reply, after;
  };
  std::map<std::string, Snapshot> snapshots_;
  std::string base_, id_, clock_ = "0", server_, error_, transportError_;
  bool open_ = false, paused_ = false, wasConnected_ = false,
       everConnected_ = false;
  uint32_t started_ = 0, lastHealth_ = 0, lastSync_ = 0, generation_ = 0;
  size_t watchId_ = 0, memory_ = 0, reconnects_ = 0, sent_ = 0, received_ = 0,
         sentBytes_ = 0, receivedBytes_ = 0;
  bool write(const Variable &, JsonVariantConst, bool);
  bool accept(JsonVariantConst, bool);
  void receive(const std::string &, const std::string &, const std::string &);
  bool publish(const std::string &, JsonVariantConst,
               const std::string &reply = "");
  bool connectTo(const std::string &);
  void report();
  void requestSync();
  void sendSnapshots();
  bool flushPending(uint32_t timeout, size_t maxBatches);
  void emit(const std::string &, const std::string &);
  std::string key(const Variable &) const;
  const Record *record(const Variable &) const;

public:
  Hub();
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
  JsonDocument status() const;
  JsonDocument instances() const;
  std::string lastError() const {
    return transportError_.empty() ? error_ : transportError_;
  }
  Scope scope(const std::string &name) { return Scope(this, name); }
};
} // namespace kinopio
