#include "Protocol.h"
#include <cmath>
#include <cstdio>
namespace kinopio {
namespace protocol {
static bool utf8(const std::string &s) {
  for (size_t i = 0; i < s.size();) {
    unsigned char c = s[i++];
    if (c < 128)
      continue;
    unsigned n;
    uint32_t x, min;
    if (c >= 0xc2 && c <= 0xdf) {
      n = 1;
      x = c & 31;
      min = 128;
    } else if (c >= 0xe0 && c <= 0xef) {
      n = 2;
      x = c & 15;
      min = 2048;
    } else if (c >= 0xf0 && c <= 0xf4) {
      n = 3;
      x = c & 7;
      min = 65536;
    } else
      return false;
    if (i + n > s.size())
      return false;
    while (n--) {
      unsigned char d = s[i++];
      if ((d & 192) != 128)
        return false;
      x = (x << 6) | (d & 63);
    }
    if (x < min || x > 0x10ffff || (x >= 0xd800 && x <= 0xdfff))
      return false;
  }
  return true;
}
bool name(const std::string &s) {
  if (s.empty() || s.size() > 128 || !utf8(s))
    return false;
  for (unsigned char c : s)
    if (c < 32 || c == 127)
      return false;
  return true;
}
static bool visit(JsonVariantConst v, unsigned depth, unsigned &nodes) {
  if (depth > 32 || ++nodes > 20000)
    return false;
  if (v.is<JsonObjectConst>()) {
    for (JsonPairConst p : v.as<JsonObjectConst>()) {
      if (!utf8(std::string(p.key().c_str(), p.key().size())) ||
          !visit(p.value(), depth + 1, nodes))
        return false;
    }
    return true;
  }
  if (v.is<JsonArrayConst>()) {
    for (JsonVariantConst a : v.as<JsonArrayConst>())
      if (!visit(a, depth + 1, nodes))
        return false;
    return true;
  }
  if (v.is<const char *>())
    return utf8(
        std::string(v.as<JsonString>().c_str(), v.as<JsonString>().size()));
  if (v.isNull() || v.is<bool>())
    return true;
  double n = v.as<double>();
  return std::isfinite(n) &&
         (std::floor(n) != n || std::fabs(n) <= 9007199254740991.0);
}
bool value(JsonVariantConst v, size_t maxBytes) {
  unsigned nodes = 0;
  return visit(v, 0, nodes) && json(v).size() <= maxBytes;
}
bool equal(JsonVariantConst a, JsonVariantConst b) {
  if (a.isNull() || b.isNull())
    return a.isNull() && b.isNull();
  if (a.is<JsonObjectConst>() || b.is<JsonObjectConst>()) {
    if (!a.is<JsonObjectConst>() || !b.is<JsonObjectConst>() ||
        a.size() != b.size())
      return false;
    for (JsonPairConst p : a.as<JsonObjectConst>()) {
      if (b[p.key()].isUnbound() || !equal(p.value(), b[p.key()]))
        return false;
    }
    return true;
  }
  if (a.is<JsonArrayConst>() || b.is<JsonArrayConst>()) {
    if (!a.is<JsonArrayConst>() || !b.is<JsonArrayConst>() ||
        a.size() != b.size())
      return false;
    for (size_t i = 0; i < a.size(); i++)
      if (!equal(a[i], b[i]))
        return false;
    return true;
  }
  if (a.is<const char *>() || b.is<const char *>())
    return a.is<const char *>() && b.is<const char *>() &&
           a.as<JsonString>() == b.as<JsonString>();
  if (a.is<bool>() || b.is<bool>())
    return a.is<bool>() && b.is<bool>() && a.as<bool>() == b.as<bool>();
  return a.as<double>() == b.as<double>();
}
bool version(const std::string &c, const std::string &w) {
  if (c.empty() || c.size() > 40 || c[0] == '0' || w.empty() || w.size() > 128)
    return false;
  for (char x : c)
    if (x < '0' || x > '9')
      return false;
  for (char x : w)
    if (!((x >= 'a' && x <= 'z') || (x >= 'A' && x <= 'Z') ||
          (x >= '0' && x <= '9') || x == '_' || x == '-'))
      return false;
  return true;
}
int compare(const std::string &a, const std::string &b) {
  return a.size() != b.size() ? (a.size() < b.size() ? -1 : 1) : a.compare(b);
}
std::string increment(std::string n) {
  for (size_t i = n.size(); i > 0; i--) {
    if (n[i - 1] != '9') {
      n[i - 1]++;
      return n;
    }
    n[i - 1] = '0';
  }
  return "1" + n;
}
std::string token(const std::string &s) {
  std::string out;
  for (unsigned char c : s) {
    out += "0123456789abcdef"[c >> 4];
    out += "0123456789abcdef"[c & 15];
  }
  return out;
}
std::string json(JsonVariantConst v) {
  if (v.is<JsonArrayConst>()) {
    std::string s = "[";
    for (JsonVariantConst item : v.as<JsonArrayConst>()) {
      if (s.size() > 1)
        s += ",";
      s += json(item);
    }
    return s + "]";
  }
  if (v.is<JsonObjectConst>()) {
    std::string s = "{";
    for (JsonPairConst item : v.as<JsonObjectConst>()) {
      if (s.size() > 1)
        s += ",";
      JsonDocument key;
      key.set(item.key());
      s += json(key.as<JsonVariantConst>()) + ":" + json(item.value());
    }
    return s + "}";
  }
  if (!v.isNull() && !v.is<bool>() && !v.is<const char *>()) {
    char buffer[32];
    double n = v.as<double>();
    if (n == 0)
      return "0";
    snprintf(buffer, sizeof(buffer), "%.17g", n);
    return buffer;
  }
  std::string s;
  serializeJson(v, s);
  return s;
}
} // namespace protocol
} // namespace kinopio

namespace kinopio {
namespace protocol {
// ArduinoJson's compact decimal parser is not correctly rounded for every
// binary64 value. Keep its structural parser and use libc for numeric tokens.
static bool numbers(const std::string &text, size_t &i, JsonVariant target) {
  auto space = [&]() {
    while (i < text.size() && (text[i] == ' ' || text[i] == '\r' ||
                               text[i] == '\n' || text[i] == '\t'))
      ++i;
  };
  auto quoted = [&]() -> std::string {
    if (i >= text.size() || text[i] != '"')
      return "";
    size_t start = i++;
    while (i < text.size()) {
      char c = text[i++];
      if (c == '"')
        return text.substr(start, i - start);
      if (c == '\\') {
        if (i >= text.size())
          return "";
        ++i;
      }
    }
    return "";
  };
  space();
  if (i >= text.size())
    return false;
  if (text[i] == '{') {
    ++i;
    space();
    while (i < text.size() && text[i] != '}') {
      auto raw = quoted();
      if (raw.empty())
        return false;
      JsonDocument key;
      if (deserializeJson(key, raw))
        return false;
      space();
      if (i >= text.size() || text[i++] != ':')
        return false;
      if (!numbers(text, i, target[key.as<JsonString>()]))
        return false;
      space();
      if (i >= text.size())
        return false;
      if (text[i] != ',')
        break;
      ++i;
      space();
      if (i >= text.size() || text[i] == '}')
        return false;
    }
    return i < text.size() && text[i++] == '}';
  }
  if (text[i] == '[') {
    ++i;
    space();
    size_t index = 0;
    while (i < text.size() && text[i] != ']') {
      if (!numbers(text, i, target[index++]))
        return false;
      space();
      if (i >= text.size())
        return false;
      if (text[i] != ',')
        break;
      ++i;
      space();
      if (i >= text.size() || text[i] == ']')
        return false;
    }
    return i < text.size() && text[i++] == ']';
  }
  if (text[i] == '"')
    return !quoted().empty();
  size_t start = i;
  while (i < text.size() && text[i] != ',' && text[i] != ']' &&
         text[i] != '}' && text[i] != ' ' && text[i] != '\n' &&
         text[i] != '\r' && text[i] != '\t')
    ++i;
  std::string token = text.substr(start, i - start);
  if (token == "true" || token == "false" || token == "null")
    return true;
  if (token.empty() || (token[0] != '-' && (token[0] < '0' || token[0] > '9')))
    return false;
  char *end = nullptr;
  double n = strtod(token.c_str(), &end);
  if (end != token.c_str() + token.size())
    return false;
  if (target.is<double>() && target.as<double>() != n)
    target.set(n);
  return true;
}
bool parse(JsonDocument &document, const std::string &text, unsigned depth) {
  if (deserializeJson(document, text,
                      DeserializationOption::NestingLimit(depth)))
    return false;
  size_t i = 0;
  if (!numbers(text, i, document.as<JsonVariant>()))
    return false;
  while (i < text.size() && (text[i] == ' ' || text[i] == '\r' ||
                             text[i] == '\n' || text[i] == '\t'))
    ++i;
  return i == text.size() && !document.overflowed();
}

} // namespace protocol
} // namespace kinopio

namespace kinopio {
namespace protocol {
bool status(JsonVariantConst v, const std::string &id, JsonDocument &out) {
  if (!v.is<JsonObjectConst>() || v["instanceId"] != id || !version("1", id) ||
      !value(v, 2048))
    return false;
  const char *allowed[] = {"instanceId",
                           "name",
                           "sdk",
                           "version",
                           "runtime",
                           "uptimeMs",
                           "connection",
                           "server",
                           "rttMs",
                           "lastSwitchReason",
                           "pendingVariables",
                           "pendingBytes",
                           "variables",
                           "subscriptions",
                           "reconnects",
                           "sentMessages",
                           "receivedMessages",
                           "sentBytes",
                           "receivedBytes",
                           "health",
                           "currentError",
                           "lastError",
                           "mesh"};
  for (auto k : allowed)
    if (!v[k].isUnbound())
      out[k] = v[k];
  for (auto k : {"name", "sdk", "version", "runtime", "connection", "health"})
    if (!v[k].isUnbound() && !v[k].is<const char *>())
      return false;
  for (auto k : {"uptimeMs", "pendingVariables", "pendingBytes", "variables",
                 "subscriptions", "reconnects", "sentMessages",
                 "receivedMessages", "sentBytes", "receivedBytes"})
    if (!v[k].isUnbound() && (!v[k].is<double>() || v[k].as<double>() < 0))
      return false;
  for (auto k : {"server", "lastSwitchReason"})
    if (!v[k].isNull() && !v[k].is<const char *>())
      return false;
  if (!v["rttMs"].isNull() &&
      (!v["rttMs"].is<double>() || v["rttMs"].as<double>() < 0))
    return false;
  std::string state = v["connection"] | "";
  if (!state.empty() && state != "starting" && state != "connecting" &&
      state != "connected" && state != "offline" && state != "error" &&
      state != "closed")
    return false;
  std::string health = v["health"] | "";
  if (!health.empty() && health != "ok" && health != "warning" &&
      health != "error")
    return false;
  for (auto k : {"currentError", "lastError"})
    if (!v[k].isNull() &&
        (!v[k]["code"].is<const char *>() ||
         !v[k]["message"].is<const char *>() || !v[k]["at"].is<double>()))
      return false;
  if (!v["mesh"].isUnbound()) {
    auto m = v["mesh"];
    std::string role = m["role"] | "";
    if (!m.is<JsonObjectConst>() ||
        (role != "discovering" && role != "candidate" && role != "leader" &&
         role != "follower" && role != "error" && role != "disabled") ||
        (!m["leaderId"].isNull() &&
         (!m["leaderId"].is<const char *>() ||
          m["leaderId"].as<JsonString>().size() > 128)) ||
        !m["members"].is<uint64_t>() || !m["reason"].is<const char *>() ||
        m["reason"].as<JsonString>().size() > 240 ||
        (!m["upstreamConnected"].isNull() &&
         !m["upstreamConnected"].is<bool>()))
      return false;
    out.remove("mesh");
    for (auto k :
         {"role", "leaderId", "members", "reason", "upstreamConnected"})
      out["mesh"][k] = m[k];
  }
  return !out.overflowed();
}
} // namespace protocol
} // namespace kinopio
