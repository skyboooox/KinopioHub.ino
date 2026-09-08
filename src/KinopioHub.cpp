#include "KinopioHub.h"
#include "core/Discovery.h"
#include "core/Protocol.h"
#include <Arduino.h>
#include <algorithm>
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
Variable::Variable(Hub *h, std::string s, std::string n)
    : hub_(h), scope_(s), name_(n) {
  if (h)
    lifetime_ = h->lifetime_;
}
Scope::Scope(Hub *h, std::string n) : hub_(h), name_(n) {
  if (h)
    lifetime_ = h->lifetime_;
}
Hub::Hub() {}
Hub::~Hub() { close(); }
bool Hub::begin(const Config &c) {
  close();
  config_ = c;
  server_.clear();
  sent_ = received_ = sentBytes_ = receivedBytes_ = reconnects_ = lastHealth_ =
      lastSync_ = 0;
  error_.clear();
  transportError_.clear();
  records_.clear();
  reports_.clear();
  syncRequests_.clear();
  memory_ = 0;
  allocator_.limit(c.maxMemoryBytes);
  clock_ = "0";
  id_ = randomId();
  started_ = millis();
  everConnected_ = false;
  paused_ = false;
  if (!protocol::name(c.namespaceName) || !protocol::name(c.name) ||
      c.group.empty() || !c.maxVariables || !c.maxMemoryBytes ||
      !c.maxValueBytes || c.maxValueBytes > 65536 ||
      c.maxMessageBytes > 16384 || c.maxMessageBytes < c.maxValueBytes + 1024 ||
      !c.maxInstances || !c.healthInterval || c.healthInterval > 2147483647 ||
      !c.peerTimeout || c.syncInterval < c.peerTimeout ||
      c.syncInterval > 2147483647) {
    error_ = "INVALID_OPTIONS";
    return false;
  }
  base_ = "kh.v3." + protocol::token(c.namespaceName);
  open_ = true;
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
  transport_.end();
  watches_.clear();
  snapshots_.clear();
  discovery_.reset();
  open_ = false;
  wasConnected_ = false;
}
void Hub::disconnect() {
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
  return protocol::token(v.scope_) + "." + protocol::token(v.name_);
}
const Hub::Record *Hub::record(const Variable &v) const {
  auto i = records_.find(key(v));
  return i == records_.end() ? nullptr : &i->second;
}
void Hub::emit(const std::string &s, const std::string &n) {
  Variable v(this, s, n);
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
  if (!open_) {
    error_ = "CLOSED";
    return false;
  }
  JsonDocument d;
  d["scope"] = v.scope_;
  d["name"] = v.name_;
  d["version"]["counter"] = protocol::increment(clock_);
  d["version"]["writer"] = id_;
  d["deleted"] = deleted;
  if (!deleted)
    d["value"] = value;
  return accept(d.as<JsonVariantConst>(), true);
}
bool Hub::accept(JsonVariantConst in, bool pending) {
  if (!in.is<JsonObjectConst>() || !in["scope"].is<const char *>() ||
      !in["name"].is<const char *>() ||
      !in["version"]["counter"].is<const char *>() ||
      !in["version"]["writer"].is<const char *>() ||
      (!in["deleted"].isUnbound() && !in["deleted"].is<bool>())) {
    error_ = "INVALID_RECORD";
    return false;
  }
  std::string s = in["scope"].as<std::string>(),
              n = in["name"].as<std::string>(),
              c = in["version"]["counter"].as<std::string>(),
              w = in["version"]["writer"].as<std::string>();
  bool deleted = in["deleted"] == true;
  if (!protocol::name(s) || !protocol::name(n) || !protocol::version(c, w) ||
      (!deleted && (in["value"].isUnbound() ||
                    !protocol::value(in["value"], config_.maxValueBytes)))) {
    error_ = "INVALID_RECORD";
    return false;
  }
  std::string k = protocol::token(s) + "." + protocol::token(n);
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
  d["scope"] = s;
  d["name"] = n;
  d["version"]["counter"] = c;
  d["version"]["writer"] = w;
  d["deleted"] = deleted;
  if (!deleted)
    d["value"] = in["value"];
  size_t bytes = protocol::json(d.as<JsonVariantConst>()).size(),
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
  emit(s, n);
  return true;
}
bool Hub::publish(const std::string &s, JsonVariantConst v,
                  const std::string &r) {
  std::string p = protocol::json(v);
  if (!transport_.publish(s, p, r)) {
    transportError_ = transport_.lastError();
    return false;
  }
  sent_++;
  sentBytes_ += p.size();
  return true;
}
void Hub::receive(const std::string &s, const std::string &p,
                  const std::string &r) {
  received_++;
  receivedBytes_ += p.size();
  JsonDocument d(&allocator_);
  if (p.size() > config_.maxMessageBytes || !protocol::parse(d, p)) {
    error_ = d.overflowed() ? "MEMORY_FULL" : "INVALID_MESSAGE";
    return;
  }
  if (s == base_ + ".sync") {
    std::string peer = d["instanceId"] | "";
    if (!protocol::version("1", peer) || peer == id_ ||
        r.compare(0, (base_ + ".inbox.").size(), base_ + ".inbox.") != 0)
      return;
    auto previous = syncRequests_.find(peer);
    if (previous != syncRequests_.end() &&
        uint32_t(millis() - previous->second) < config_.peerTimeout)
      return;
    if (previous == syncRequests_.end() &&
        syncRequests_.size() >= config_.maxInstances)
      syncRequests_.erase(syncRequests_.begin());
    syncRequests_[peer] = millis();
    if (!snapshots_.count(peer) && snapshots_.size() >= config_.maxInstances)
      return;
    snapshots_.emplace(peer, Snapshot{r, ""});
  } else if (s.compare(0, (base_ + ".health.").size(), base_ + ".health.") ==
             0) {
    std::string peer = s.substr((base_ + ".health.").size());
    uint32_t interval = d["interval"] | 0u;
    JsonDocument validated(&allocator_);
    if (!protocol::status(d["status"], peer, validated) || !interval ||
        interval > 2147483647 || measureJson(d["status"]) > 2048)
      return;
    if (!reports_.count(peer) && reports_.size() >= config_.maxInstances)
      reports_.erase(reports_.begin());
    auto &row = reports_[peer];
    validated.shrinkToFit();
    row.data = std::move(validated);
    row.seen = millis();
    row.interval = interval;
  } else {
    const std::string expected = base_ + ".updates." +
                                 protocol::token(d["scope"] | "") + "." +
                                 protocol::token(d["name"] | "");
    if (s != expected && s != base_ + ".inbox." + id_) {
      error_ = "INVALID_SUBJECT";
      return;
    }
    accept(d.as<JsonVariantConst>(), false);
  }
}
void Hub::loop() {
  if (!open_ || paused_)
    return;
  if (discovery_) {
    std::string found = discovery_->poll(connected());
    if (!found.empty() && found != server_)
      connectTo(found);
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
    snapshots_.clear();
    if (wasConnected_)
      transportError_ = transport_.lastError();
    wasConnected_ = false;
    return;
  }
  if (!wasConnected_) {
    if (!transport_.subscribe(base_ + ".updates.>") ||
        !transport_.subscribe(base_ + ".sync") ||
        !transport_.subscribe(base_ + ".health.*") ||
        !transport_.subscribe(base_ + ".inbox." + id_) || !transport_.flush()) {
      if (!open_ || paused_)
        return;
      transportError_ = transport_.lastError();
      transport_.end();
      connectTo(server_);
      return;
    }
    if (generation != generation_ || !open_ || paused_ ||
        !transport_.connected())
      return;
    transportError_.clear();
    wasConnected_ = true;
    if (everConnected_)
      reconnects_++;
    everConnected_ = true;
    for (auto &row : records_)
      row.second.pending = true;
    requestSync();
    report();
  }
  bool pending = false;
  for (auto &row : records_)
    if (row.second.pending) {
      pending = true;
      break;
    }
  if (pending)
    flushPending(5000, 1);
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
bool Hub::flush(uint32_t timeout) {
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
      if (!publish(base_ + ".updates." + row->first,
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
JsonDocument Hub::status() const {
  JsonDocument d;
  d["instanceId"] = id_;
  d["name"] = config_.name;
  d["sdk"] = "arduino";
  d["version"] = VERSION;
  d["runtime"] = "esp32-arduino";
  d["uptimeMs"] = uint32_t(millis() - started_);
  d["connection"] = !open_            ? "closed"
                    : connected()     ? "connected"
                    : server_.empty() ? "connecting"
                                      : "offline";
  d["server"] = server_;
  d["health"] = error_.empty() && transportError_.empty() && connected()
                    ? "ok"
                    : "warning";
  // Keep transport diagnostics visible to peers and serial test tooling.
  if (!transportError_.empty() || !error_.empty()) {
    d["currentError"]["code"] =
        transportError_.empty() ? error_ : "TRANSPORT_ERROR";
    d["currentError"]["message"] = lastError().substr(0, 240);
    d["currentError"]["at"] = static_cast<uint64_t>(time(nullptr)) * 1000;
  } else {
    d["currentError"] = nullptr;
  }
  size_t pending = 0, bytes = 0;
  for (auto &r : records_)
    if (r.second.pending) {
      pending++;
      bytes += r.second.bytes;
    }
  d["pendingVariables"] = pending;
  d["pendingBytes"] = bytes;
  d["variables"] = records_.size();
  d["subscriptions"] = connected() ? 4 : 0;
  d["reconnects"] = reconnects_;
  d["sentMessages"] = sent_;
  d["receivedMessages"] = received_;
  d["sentBytes"] = sentBytes_;
  d["receivedBytes"] = receivedBytes_;
  return d;
}
void Hub::report() {
  auto s = status();
  JsonDocument d;
  d["status"] = s;
  d["interval"] = config_.healthInterval;
  publish(base_ + ".health." + id_, d.as<JsonVariantConst>());
  lastHealth_ = millis();
}
JsonDocument Hub::instances() const {
  JsonDocument d;
  auto a = d.to<JsonArray>();
  for (auto &r : reports_) {
    auto o = a.add<JsonObject>();
    o.set(r.second.data.as<JsonObjectConst>());
    bool fresh =
        uint32_t(millis() - r.second.seen) < uint64_t(r.second.interval) * 3;
    o["fresh"] = fresh;
    o["online"] = connected() ? (fresh ? "online" : "offline") : "unknown";
  }
  return d;
}
} // namespace kinopio
