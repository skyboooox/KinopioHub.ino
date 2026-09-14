#include "Discovery.h"
#include "Protocol.h"
#include <HTTPClient.h>
#include <WiFi.h>
#include <algorithm>
#include <esp_system.h>
#include <mbedtls/md.h>
namespace kinopio {
static std::string payloadBytes(const std::string &raw) {
  size_t start = raw.find("\"payload\"");
  if (start == std::string::npos)
    return "";
  start = raw.find('{', start);
  if (start == std::string::npos)
    return "";
  unsigned depth = 0;
  bool quoted = false, escape = false;
  for (size_t i = start; i < raw.size(); i++) {
    char c = raw[i];
    if (quoted) {
      if (escape)
        escape = false;
      else if (c == '\\')
        escape = true;
      else if (c == '"')
        quoted = false;
    } else if (c == '"')
      quoted = true;
    else if (c == '{' || c == '[')
      depth++;
    else if (c == '}' || c == ']') {
      if (--depth == 0)
        return raw.substr(start, i - start + 1);
    }
  }
  return "";
}
static std::string hash(const std::string &s, const std::string &key = "") {
  unsigned char out[32];
  auto md = mbedtls_md_info_from_type(MBEDTLS_MD_SHA256);
  if (key.empty())
    mbedtls_md(md, (const unsigned char *)s.data(), s.size(), out);
  else
    mbedtls_md_hmac(md, (const unsigned char *)key.data(), key.size(),
                    (const unsigned char *)s.data(), s.size(), out);
  std::string h;
  for (auto c : out) {
    h += "0123456789abcdef"[c >> 4];
    h += "0123456789abcdef"[c & 15];
  }
  return h;
}
static bool verified(const std::string &raw, JsonVariantConst envelope,
                     const std::string &key) {
  std::string bytes = payloadBytes(raw);
  JsonDocument signedPayload;
  if (bytes.empty() || deserializeJson(signedPayload, bytes,
                                       DeserializationOption::NestingLimit(16)))
    return false;
  return protocol::equal(signedPayload.as<JsonVariantConst>(),
                         envelope["payload"]) &&
         envelope["signature"] == hash(bytes, key);
}
Discovery::Discovery(const Config &c) : config_(c) {
  JsonDocument d;
  d["group"] = c.group;
  if (!c.password.empty())
    d["pass"] = c.password;
  if (!c.token.empty())
    d["token"] = c.token;
  auto a = d["upstreams"].to<JsonArray>();
  auto urls = c.upstreams;
  std::sort(urls.begin(), urls.end());
  for (auto &u : urls)
    a.add(u);
  if (!c.user.empty())
    d["user"] = c.user;
  std::string identity = protocol::json(d.as<JsonVariantConst>());
  domain_ = hash(identity);
  key_ = hash("kinopio-mesh-control-v1:" + identity);
}
Discovery::~Discovery() { udp_.stop(); }
std::string Discovery::poll(bool connected) {
  if (WiFi.status() != WL_CONNECTED) {
    if (started_)
      udp_.stop();
    started_ = false;
    return "";
  }
  if (!started_) {
    started_ = udp_.beginMulticast(IPAddress(239, 255, 42, 100), 44480);
    if (!started_)
      return "";
  }
  int size = udp_.parsePacket();
  if (size <= 0)
    return "";
  // A healthy client follows the current broker until its connection closes.
  // Drain hints without JSON parsing or HTTP probes while connected.
  if (connected || size > 2048) {
    while (udp_.available())
      udp_.read();
    return "";
  }
  std::string raw(size, '\0');
  udp_.read((uint8_t *)&raw[0], size);
  IPAddress address = udp_.remoteIP();
  JsonDocument d;
  if (deserializeJson(d, raw))
    return "";
  auto p = d["payload"];
  if (p["domain"] != domain_ || p["protocol"] != protocol::PROTOCOL || p["kind"] != "hint" ||
      !verified(raw, d.as<JsonVariantConst>(), key_))
    return "";
  unsigned port = p["port"] | 0u;
  std::string peer = p["id"] | "";
  if (!port || port > 65535 || !protocol::version("1", peer) ||
      peer.size() > 80 || !p["seq"].is<uint64_t>())
    return "";
  auto previous = probes_.find(peer);
  if (previous != probes_.end() && uint32_t(millis() - previous->second) < 1500)
    return "";
  if (previous == probes_.end() && probes_.size() >= 32)
    probes_.erase(probes_.begin());
  probes_[peer] = millis();
  char challenge[25];
  snprintf(challenge, sizeof(challenge), "%08lx%08lx",
           (unsigned long)esp_random(), (unsigned long)esp_random());
  JsonDocument request;
  auto q = request["payload"].to<JsonObject>();
  q["protocol"] = protocol::PROTOCOL;
  q["domain"] = domain_;
  q["kind"] = "discover";
  q["challenge"] = challenge;
  request["signature"] = hash(protocol::json(q), key_);
  NetworkClient tcpClient;
  HTTPClient http;
  http.setConnectTimeout(500);
  http.setTimeout(500);
  std::string url = "http://" + std::string(address.toString().c_str()) + ":" +
                    std::to_string(port) + "/kinopio-mesh/v1";
  if (!http.begin(tcpClient, url.c_str()))
    return "";
  http.addHeader("Content-Type", "application/json");
  std::string body = protocol::json(request.as<JsonVariantConst>());
  int code = http.POST((uint8_t *)body.data(), body.size());
  if (code != 200 || http.getSize() < 0 || http.getSize() > 16384) {
    http.end();
    return "";
  }
  String response = http.getString();
  http.end();
  JsonDocument reply;
  if (deserializeJson(reply, response))
    return "";
  auto rp = reply["payload"];
  if (rp["protocol"] != protocol::PROTOCOL || rp["domain"] != domain_ ||
      rp["kind"] != "discovery" || rp["challenge"] != challenge ||
      rp["member"]["id"] != peer ||
      !verified(std::string(response.c_str(), response.length()),
                reply.as<JsonVariantConst>(), key_))
    return "";
  unsigned broker = rp["member"]["broker"]["port"] | 0u;
  if (!broker || broker > 65535)
    return "";
  return "nats://" + std::string(address.toString().c_str()) + ":" +
         std::to_string(broker);
}
} // namespace kinopio
