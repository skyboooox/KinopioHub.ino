#include "../KinopioHub.h"
#include "Protocol.h"
#include <algorithm>
namespace kinopio {
bool Variable::setValue(JsonVariantConst v) {
  return valid() && hub_->write(*this, v, false);
}
bool Variable::setJson(const std::string &s) {
  JsonDocument d;
  if (!valid() || s.size() > hub_->config_.maxValueBytes ||
      !protocol::parse(d, s, 33)) {
    if (valid())
      hub_->error_ = "INVALID_VALUE";
    return false;
  }
  return setValue(d.as<JsonVariantConst>());
}
bool Variable::erase() {
  JsonDocument d;
  return valid() && hub_->write(*this, d.as<JsonVariantConst>(), true);
}
JsonDocument Variable::value() const {
  JsonDocument d;
  auto r = valid() ? hub_->record(*this) : nullptr;
  if (r && r->data["deleted"] != true)
    d.set(r->data["value"]);
  return d;
}
JsonDocument Variable::get(JsonVariantConst fallback) const {
  auto r = valid() ? hub_->record(*this) : nullptr;
  JsonDocument d;
  if (r && r->data["deleted"] != true) d.set(r->data["value"]);
  else protocol::parse(d, protocol::json(fallback), 33);
  return d;
}
size_t Variable::watchValue(std::function<void(JsonVariantConst)> callback) {
  if (!callback) return 0;
  return watch([callback](const Variable& variable) {
    auto snapshot=variable.value(); callback(snapshot.as<JsonVariantConst>());
  });
}
bool Variable::publish(JsonVariantConst value) {
  return valid() && hub_->messaging_ && hub_->messaging_->publish(name_,value);
}
Subscription Variable::subscribe(MessageHandler handler) {
  return valid() && hub_->messaging_ ? hub_->messaging_->subscribe(name_,std::move(handler),{}) : Subscription();
}
Subscription Variable::handle(AutoHandler handler) {
  return valid() && hub_->messaging_ ? hub_->messaging_->subscribe(name_,{},std::move(handler)) : Subscription();
}
Request Variable::request(JsonVariantConst value,ReplyHandler callback,const RequestOptions& options) {
  if(valid() && hub_->messaging_)return hub_->messaging_->request(name_,value,std::move(callback),options);
  if(callback){JsonDocument empty;callback(empty.as<JsonVariantConst>(),"CLOSED");}return Request();
}
bool Variable::exists() const {
  auto r = valid() ? hub_->record(*this) : nullptr;
  return r && r->data["deleted"] != true;
}
bool Variable::pending() const {
  auto r = valid() ? hub_->record(*this) : nullptr;
  return r && r->pending;
}
std::string Variable::versionCounter() const {
  auto r = valid() ? hub_->record(*this) : nullptr;
  return r ? r->data["version"]["counter"].as<std::string>() : "";
}
std::string Variable::versionWriter() const {
  auto r = valid() ? hub_->record(*this) : nullptr;
  return r ? r->data["version"]["writer"].as<std::string>() : "";
}
size_t Variable::watch(std::function<void(const Variable &)> fn) {
  if (!valid() || !fn || !protocol::name(name_))
    return 0;
  size_t count = 0;
  for (const auto &row : hub_->watches_)
    count += row.second.size();
  if (count >= hub_->config_.maxVariables) {
    hub_->error_ = "MEMORY_FULL";
    return 0;
  }
  auto id = ++hub_->watchId_;
  hub_->watches_[hub_->key(*this)].push_back({id, fn});
  fn(*this);
  return id;
}
void Variable::unwatch(size_t id) {
  if (!valid())
    return;
  auto row = hub_->watches_.find(hub_->key(*this));
  if (row == hub_->watches_.end())
    return;
  auto &w = row->second;
  w.erase(std::remove_if(w.begin(), w.end(),
                         [id](const Hub::Watch &w) { return w.id == id; }),
          w.end());
  if (w.empty())
    hub_->watches_.erase(row);
}
} // namespace kinopio
