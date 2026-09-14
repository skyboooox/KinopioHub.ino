#include "KinopioHub.h"
#include "core/Discovery.h"
#include "core/Protocol.h"
#include <Arduino.h>
#include <algorithm>
#include <utility>
#include <ctime>
#include <esp_system.h>
namespace kinopio {
static std::string randomId() {
  char s[33];
  snprintf(s, sizeof(s), "%08lx%08lx%08lx%08lx", (unsigned long)esp_random(),
           (unsigned long)esp_random(), (unsigned long)esp_random(),
           (unsigned long)esp_random());
  return s;
}
Variable::Variable(Hub *h, std::string n)
    : hub_(h), name_(n) {
  if (h)
    lifetime_ = h->lifetime_;
}
Hub::Hub() {}
Hub::Hub(const std::string &namespaceName)
    : namespace_(namespaceName), namespaceInitialized_(true) {}
const std::string &Hub::namespaceName() const {
  // Global Hub objects must not consume entropy during static initialization.
  // Normal first access occurs in setup()/begin(), after Wi-Fi is started.
  if (!namespaceInitialized_) {
    uint8_t bytes[16];
    esp_fill_random(bytes, sizeof(bytes));
    bytes[6] = (bytes[6] & 0x0f) | 0x40;
    bytes[8] = (bytes[8] & 0x3f) | 0x80;
    const auto hex = protocol::token(std::string(reinterpret_cast<char *>(bytes), sizeof(bytes)));
    namespace_ = hex.substr(0, 8) + "-" + hex.substr(8, 4) + "-" + hex.substr(12, 4) +
                 "-" + hex.substr(16, 4) + "-" + hex.substr(20);
    namespaceInitialized_ = true;
  }
  return namespace_;
}
Variable Hub::var(const std::string &name) {
  if (!protocol::name(name)) {
    error_ = "INVALID_NAME";
    return Variable();
  }
  if (!references_.count(name) && references_.size() >= config_.maxVariables) {
    error_ = "MEMORY_FULL"; return Variable();
  }
  references_.insert(name);
  return Variable(this, name);
}
Hub::~Hub() { close(); }
bool Hub::begin(const Config &c) {
  close();
  config_ = c;
  draining_ = false;
  references_.clear();
  server_.clear();
  lastHealth_ =
      lastSync_ = 0;
  error_.clear();
  transportError_.clear();
  records_.clear();
  syncRequests_.clear();
  memory_ = 0;
  allocator_.limit(c.maxMemoryBytes);
  clock_ = "0";
  id_ = randomId();
  started_ = millis();
  paused_ = false;
  if (!protocol::name(namespaceName()) ||
      c.group.empty() || !c.maxVariables || !c.maxMemoryBytes ||
      !c.maxValueBytes || c.maxValueBytes > 65536 ||
      c.maxMessageBytes > 16384 || c.maxMessageBytes < c.maxValueBytes + 1024 ||
      !c.healthInterval || c.healthInterval > 2147483647 ||
      !c.messaging.subscriptions || c.messaging.subscriptions > 16 ||
      !c.messaging.requests || c.messaging.requests > 4 ||
      !c.messaging.pendingMessages || c.messaging.pendingMessages > 32 ||
      !c.messaging.pendingBytes || c.messaging.pendingBytes > 32768 ||
      !c.messaging.payloadBytes || c.messaging.payloadBytes > 8192 ||
      !c.peerTimeout || c.syncInterval < c.peerTimeout ||
      c.syncInterval > 2147483647) {
    error_ = "INVALID_OPTIONS";
    return false;
  }
  base_ = "_sys.v4." + protocol::token(namespaceName());
  open_ = true;
  messaging_ = std::make_shared<Messaging>(transport_, namespaceName(), c.messaging);
  if (c.server.empty()) {
    discovery_.reset(new Discovery(c));
    return true;
  }
  return connectTo(c.server);
}
bool Hub::connectTo(const std::string &url) {
  TransportConfig t;
  size_t start;
  if (url.compare(0, 7, "nats://") == 0)
    start = 7;
  else if (url.compare(0, 6, "tls://") == 0) {
    start = 6;
    t.tls = true;
  } else {
    error_ = "INVALID_SERVER";
    return false;
  }
  std::string hp = url.substr(start);
  if (!hp.empty() && hp.back() == '/')
    hp.pop_back();
  if (hp.find_first_of("/@?#") != std::string::npos) {
    error_ = "INVALID_SERVER";
    return false;
  }
  size_t p = hp.rfind(':');
  t.host = hp.substr(0, p);
  if (p != std::string::npos) {
    std::string port = hp.substr(p + 1);
    if (port.empty() ||
        port.find_first_not_of("0123456789") != std::string::npos ||
        port.size() > 5) {
      error_ = "INVALID_SERVER";
      return false;
    }
    unsigned n = strtoul(port.c_str(), nullptr, 10);
    if (!n || n > 65535) {
      error_ = "INVALID_SERVER";
      return false;
    }
    t.port = n;
  }
  if (t.host.empty()) {
    error_ = "INVALID_SERVER";
    return false;
  }
  t.tlsFirst = config_.tlsFirst;
  t.user = config_.user;
  t.password = config_.password;
  t.token = config_.token;
  t.caCertificate = config_.caCertificate;
  t.maxPayload = config_.maxMessageBytes;
  if (messaging_) messaging_->disconnected();
  stateReceipt_ = subscriptionReceipt_ = 0;
  stateSent_.clear();
  transport_.end();
  wasConnected_ = false;
  snapshots_.clear();
  server_ = url;
  const bool started =
      transport_.begin(t, [this](const std::string &s, const std::string &p,
                                 const std::string &r) { receive(s, p, r); });
  if (!started)
    transportError_ = transport_.lastError();
  return started;
}
void Hub::close() {
  ++generation_;
  auto messages = messaging_;
  if (messages) messages->close();
  stateReceipt_ = subscriptionReceipt_ = 0;
  stateSent_.clear();
  if (drainHandler_) { auto callback = std::exchange(drainHandler_, {}); callback("CLOSED"); }
  draining_ = false;
  transport_.end();
  watches_.clear();
  snapshots_.clear();
  discovery_.reset();
  open_ = false;
  wasConnected_ = false;
}
void Hub::disconnect() {
  if (messaging_) messaging_->disconnected();
  stateReceipt_ = subscriptionReceipt_ = 0;
  stateSent_.clear();
  paused_ = true;
  snapshots_.clear();
  transport_.end();
  wasConnected_ = false;
}
void Hub::reconnect() {
  if (!open_)
    return;
  paused_ = false;
  if (!server_.empty())
    connectTo(server_);
}
std::string Hub::key(const Variable &v) const {
  return protocol::token(v.name_);
}
const Hub::Record *Hub::record(const Variable &v) const {
  auto i = records_.find(key(v));
  return i == records_.end() ? nullptr : &i->second;
}
void Hub::emit(const std::string &n) {
  Variable v(this, n);
  auto i = watches_.find(key(v));
  if (i == watches_.end())
    return;
  auto callbacks = i->second;
  auto generation = generation_;
  for (auto &w : callbacks) {
    w.callback(v);
    if (generation != generation_)
      break;
  }
}
bool Hub::write(const Variable &v, JsonVariantConst value, bool deleted) {
  if (draining_) { error_ = "DRAINING"; return false; }
  if (!open_) {
    error_ = "CLOSED";
    return false;
  }
  JsonDocument d;
  d["name"] = v.name_;
  d["version"]["counter"] = protocol::increment(clock_);
  d["version"]["writer"] = id_;
  d["deleted"] = deleted;
  if (!deleted)
    d["value"] = value;
  return accept(d.as<JsonVariantConst>(), true);
}
bool Hub::accept(JsonVariantConst in, bool pending) {
  if (!in.is<JsonObjectConst>() || !in["scope"].isUnbound() ||
      !in["name"].is<const char *>() ||
      !in["version"]["counter"].is<const char *>() ||
      !in["version"]["writer"].is<const char *>() ||
      (!in["deleted"].isUnbound() && !in["deleted"].is<bool>())) {
    error_ = "INVALID_RECORD";
    return false;
  }
  std::string n = in["name"].as<std::string>(),
              c = in["version"]["counter"].as<std::string>(),
              w = in["version"]["writer"].as<std::string>();
  bool deleted = in["deleted"] == true;
  if (!protocol::name(n) || !protocol::version(c, w) ||
      (!deleted && (in["value"].isUnbound() ||
                    !protocol::value(in["value"], config_.maxValueBytes)))) {
    error_ = "INVALID_RECORD";
    return false;
  }
  std::string k = protocol::token(n);
  auto old = records_.find(k);
  if (old != records_.end()) {
    auto o = old->second.data.as<JsonVariantConst>();
    int cmp = protocol::compare(c, o["version"]["counter"].as<std::string>());
    if (!cmp)
      cmp = w.compare(o["version"]["writer"].as<std::string>());
    if (cmp < 0)
      return true;
    if (!cmp) {
      if (deleted != (o["deleted"] == true) ||
          (!deleted && !protocol::equal(in["value"], o["value"]))) {
        error_ = "VERSION_COLLISION";
        return false;
      }
      return true;
    }
  }
  JsonDocument d(&allocator_);
  d["name"] = n;
  d["version"]["counter"] = c;
  d["version"]["writer"] = w;
  d["deleted"] = deleted;
  if (!deleted)
    d["value"] = in["value"];
  const std::string owned = protocol::json(d.as<JsonVariantConst>());
  // Deserialize a const owned string to duplicate ArduinoJson static-array links.
  if (!protocol::parse(d, owned)) { error_ = "MEMORY_FULL"; return false; }
  size_t bytes = owned.size(),
         before = old == records_.end()
                      ? 0
                      : protocol::json(old->second.data.as<JsonVariantConst>())
                            .size();
  if (d.overflowed() ||
      (old == records_.end() && records_.size() >= config_.maxVariables) ||
      memory_ - before + bytes > config_.maxMemoryBytes) {
    error_ = "MEMORY_FULL";
    return false;
  }
  d.shrinkToFit();
  auto &r = records_[k];
  r.data = std::move(d);
  r.pending = pending;
  r.bytes = bytes;
  memory_ = memory_ - before + bytes;
  if (protocol::compare(c, clock_) > 0)
    clock_ = c;
  emit(n);
  return true;
}
bool Hub::publish(const std::string &s, JsonVariantConst v,
                  const std::string &r) {
  std::string p = protocol::json(v);
  if (!transport_.publish(s, p, r)) {
    transportError_ = transport_.lastError();
    return false;
  }
  return true;
}
void Hub::receive(const std::string &s, const std::string &p,
                  const std::string &r) {
  JsonDocument d(&allocator_);
  if (p.size() > config_.maxMessageBytes || !protocol::parse(d, p)) {
    error_ = d.overflowed() ? "MEMORY_FULL" : "INVALID_MESSAGE";
    return;
  }
  if (s == base_ + ".sync") {
    if (!d["instanceId"].is<const char *>())
      return;
    std::string peer = d["instanceId"].as<std::string>();
    if (!protocol::version("1", peer) || peer == id_ ||
        r.compare(0, (base_ + ".inbox.").size(), base_ + ".inbox.") != 0 ||
        !protocol::version("1", r.substr((base_ + ".inbox.").size())))
      return;
    auto previous = syncRequests_.find(peer);
    if (previous != syncRequests_.end() &&
        uint32_t(millis() - previous->second) < config_.peerTimeout)
      return;
    if (previous == syncRequests_.end() &&
        syncRequests_.size() >= 32)
      syncRequests_.erase(syncRequests_.begin());
    syncRequests_[peer] = millis();
    if (!snapshots_.count(peer) && snapshots_.size() >= 32)
      return;
    snapshots_.emplace(peer, Snapshot{r, ""});
  } else {
    const std::string expected = protocol::token(namespaceName()) + "." +
                                 protocol::token(d["name"].as<std::string>());
    if (s != expected && s != base_ + ".inbox." + id_) {
      error_ = "INVALID_SUBJECT";
      return;
    }
    accept(d.as<JsonVariantConst>(), false);
  }
}
void Hub::loop() {
  if (!open_) return;
  if (paused_) {
    auto messaging=messaging_;if(messaging)messaging->loop();
    if (draining_) { auto callback=std::exchange(drainHandler_, {});close();if(callback)callback("DISCONNECTED"); }
    return;
  }
  if (discovery_ && !draining_) {
    std::string found = discovery_->poll(connected());
    if (!found.empty() && found != server_) {
      connectTo(found);
    }
  }
  if (server_.empty())
    return;
  auto generation = generation_;
  transport_.loop();
  if (generation != generation_)
    return;
  if (!open_ || paused_ || server_.empty())
    return;
  bool now = transport_.connected();
  if (!now) {
    if (messaging_) messaging_->loop();
    if (draining_) {auto callback=std::exchange(drainHandler_, {});close();if(callback)callback("DISCONNECTED");return;}
    stateReceipt_ = subscriptionReceipt_ = 0;
    stateSent_.clear();
    snapshots_.clear();
    if (wasConnected_)
      transportError_ = transport_.lastError();
    wasConnected_ = false;
    return;
  }
  if (!wasConnected_) {
    if (!subscriptionReceipt_) {
      if (!transport_.subscribe(protocol::token(namespaceName()) + ".*") ||
          !transport_.subscribe(base_ + ".sync") ||
          !transport_.subscribe(base_ + ".inbox." + id_)) {
        transportError_ = transport_.lastError();
        connectTo(server_); return;
      }
      subscriptionReceipt_ = transport_.beginFlush();
      subscriptionDeadline_ = millis() + 5000;
      return;
    }
    if (!transport_.flushComplete(subscriptionReceipt_)) {
      if (int32_t(millis() - subscriptionDeadline_) >= 0) {
        transportError_ = "Subscription PONG timed out"; connectTo(server_);
      }
      return;
    }
    subscriptionReceipt_ = 0;
    transportError_.clear();
    wasConnected_ = true;
    for (auto &row : records_)
      row.second.pending = true;
    requestSync();
    report();
  }
  progressPending();
  auto messaging = messaging_;
  if (messaging) messaging->loop();
  if (generation != generation_ || !open_) return;
  if (draining_ && (messaging->drained() || int32_t(millis() - drainDeadline_) >= 0)) {
    std::string error = int32_t(millis() - drainDeadline_) >= 0 ? "DRAIN_TIMEOUT" : messaging->drainError();
    bool pending = stateReceipt_ != 0;
    for (auto& row : records_) pending = pending || row.second.pending;
    if (!error.empty() || !pending) {
      auto callback = std::exchange(drainHandler_, {});
      close(); if (callback) callback(error); return;
    }
  }
  if (generation != generation_ || !connected())
    return;
  sendSnapshots();
  if (uint32_t(millis() - lastSync_) >= config_.syncInterval)
    requestSync();
  if (uint32_t(millis() - lastHealth_) >= config_.healthInterval)
    report();
}
void Hub::requestSync() {
  JsonDocument request;
  request["instanceId"] = id_;
  lastSync_ = millis();
  publish(base_ + ".sync", request.as<JsonVariantConst>(),
          base_ + ".inbox." + id_);
}
void Hub::sendSnapshots() {
  // Keep socket writes out of receive callbacks and bound each loop's burst.
  const uint32_t started = millis();
  size_t budget = 4;
  while (budget && uint32_t(millis() - started) < 10 && !snapshots_.empty()) {
    auto job = snapshots_.begin();
    auto row = records_.upper_bound(job->second.after);
    if (row == records_.end()) {
      snapshots_.erase(job);
      report();
      --budget;
      continue;
    }
    if (!publish(job->second.reply, row->second.data.as<JsonVariantConst>()))
      return;
    job->second.after = row->first;
    --budget;
  }
}
void Hub::progressPending() {
  if (stateReceipt_) {
    if (!transport_.flushComplete(stateReceipt_)) {
      if (int32_t(millis() - stateDeadline_) >= 0) {
        transportError_ = "State PONG timed out";
        stateReceipt_ = 0; stateSent_.clear();
        connectTo(server_);
      }
      return;
    }
    for (auto& item : stateSent_) {
      auto row=records_.find(item.first);
      if(row!=records_.end() && protocol::json(row->second.data["version"])==item.second) row->second.pending=false;
    }
    stateSent_.clear();stateReceipt_=0;transportError_.clear();
  }
  for(auto& row:records_) {
    if(!row.second.pending) continue;
    if(!publish(protocol::token(namespaceName())+"."+row.first,row.second.data.as<JsonVariantConst>())) return;
    stateSent_.push_back({row.first,protocol::json(row.second.data["version"])});
    if(stateSent_.size()>=8) break;
  }
  if(!stateSent_.empty()){stateReceipt_=transport_.beginFlush();stateDeadline_=millis()+5000;}
}
bool Hub::drain(DrainHandler callback,uint32_t timeout) {
  if(!messaging_ || !open_ || draining_ || !timeout || timeout>2147483647) {error_="INVALID_OPTIONS";return false;}
  if(!messaging_->drain({},timeout))return false;
  draining_=true;drainDeadline_=millis()+timeout;drainHandler_=std::move(callback);return true;
}
bool Hub::flush(uint32_t timeout) {
  if (messaging_ && messaging_->inHandler()) { error_ = "DRAIN_IN_HANDLER"; return false; }
  return flushPending(timeout, SIZE_MAX);
}
bool Hub::flushPending(uint32_t timeout, size_t maxBatches) {
  const uint32_t started = millis();
  const uint32_t generation = generation_;
  if (!connected()) {
    if (transportError_.empty())
      transportError_ = "Not connected";
    return false;
  }
  std::string after;
  while (maxBatches--) {
    std::vector<std::pair<std::string, std::string>> sent;
    sent.reserve(8);
    auto row = records_.upper_bound(after);
    for (; row != records_.end() && sent.size() < 8; ++row) {
      after = row->first;
      if (!row->second.pending)
        continue;
      // A native socket write can overrun this deadline by its send timeout.
      if (uint32_t(millis() - started) >= timeout) {
        transportError_ = "Flush timed out";
        return false;
      }
      if (!publish(protocol::token(namespaceName()) + "." + row->first,
                   row->second.data.as<JsonVariantConst>()))
        return false;
      sent.push_back({row->first, protocol::json(row->second.data["version"])});
    }
    const bool finished = row == records_.end();
    const uint32_t elapsed = uint32_t(millis() - started);
    if (elapsed >= timeout) {
      transportError_ = "Flush timed out";
      return false;
    }
    if (!transport_.flush(timeout - elapsed)) {
      transportError_ = transport_.lastError();
      return false;
    }
    if (generation != generation_ || !connected())
      return false;
    // Only metadata survives callbacks; a newer local version stays pending.
    for (auto &item : sent) {
      auto i = records_.find(item.first);
      if (i != records_.end() &&
          protocol::json(i->second.data["version"]) == item.second)
        i->second.pending = false;
    }
    transportError_.clear();
    if (finished)
      return true;
  }
  return true;
}
JsonDocument Hub::healthStatus() const {
  JsonDocument d;
  d["instanceId"] = id_;
  d["namespace"] = namespaceName();
  d["sdk"] = "arduino";
  d["version"] = VERSION;
  d["connection"] = !open_            ? "closed"
                    : connected()     ? "connected"
                    : server_.empty() ? "connecting"
                                      : "offline";
  const std::string messageError = messaging_ ? messaging_->error() : "";
  d["health"] = error_.empty() && transportError_.empty() && messageError.empty() && connected()
                    ? "ok"
                    : "warning";
  // Keep transport diagnostics visible to peers and serial test tooling.
  if (!transportError_.empty() || !error_.empty() || !messageError.empty()) {
    d["currentError"]["code"] =
        !transportError_.empty() ? "TRANSPORT_ERROR" : !messageError.empty() ? messageError : error_;
    d["currentError"]["message"] = lastError().substr(0, 240);
    d["currentError"]["at"] = static_cast<uint64_t>(time(nullptr)) * 1000;
  }
  return d;
}
JsonDocument Hub::status() const {
  auto d=healthStatus();
  d["runtime"]="esp32-arduino";
  d["uptimeMs"]=uint32_t(millis()-started_);
  d["server"]=server_;
  size_t pending = 0, bytes = 0;
  for (auto &r : records_)
    if (r.second.pending) {
      pending++;
      bytes += r.second.bytes;
    }
  d["pendingVariables"] = pending;
  d["pendingBytes"] = bytes;
  d["variables"] = records_.size();
  d["subscriptions"] = connected() ? 3 : 0;
  if (messaging_) {
    auto m=messaging_->status(); auto o=d["messaging"].to<JsonObject>();
    o["phase"]=!open_?"closed":draining_?"draining":connected()?"active":"offline";
    o["subscriptions"]=m.subscriptions;o["pendingRequests"]=m.pendingRequests;
    o["pendingMessages"]=m.pendingMessages;o["pendingBytes"]=m.pendingBytes;
    o["inFlightHandlers"]=m.inFlightHandlers;o["droppedMessages"]=m.droppedMessages;
  }
  return d;
}
void Hub::report() {
  auto s = healthStatus();
  JsonDocument d;
  d["status"] = s;
  d["interval"] = config_.healthInterval;
  if (measureJson(s) <= 2048) publish(base_ + ".health." + id_, d.as<JsonVariantConst>());
  lastHealth_ = millis();
}
} // namespace kinopio
