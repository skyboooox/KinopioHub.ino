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
  if (!valid() || !fn || !protocol::name(scope_) || !protocol::name(name_))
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
