#include "../src/core/Protocol.h"
#include <cassert>
#include <cmath>
#include <iostream>
using namespace kinopio::protocol;
int main() {
  assert(name("中文 name"));
  assert(!name(""));
  assert(!name(std::string("a\0b", 3)));
  assert(!name("\xed\xa0\x80"));
  assert(!name(std::string(129, 'a')));
  assert(token("中") == "e4b8ad");
  assert(version(std::string(40, '9'), "writer_-9"));
  assert(!version("01", "x"));
  assert(!version(std::string(41, '1'), "x"));
  assert(!version("1", "a.b"));
  assert(compare("999999999999999999999999999999999999999",
                 "1000000000000000000000000000000000000000") < 0);
  assert(increment("999") == "1000");
  JsonDocument a, b;
  assert(!deserializeJson(a, R"({"z":[true,null,1],"a":{"2":2,"1":1}})"));
  assert(!deserializeJson(b, R"({"a":{"1":1,"2":2},"z":[true,null,1.0]})"));
  assert(equal(a.as<JsonVariantConst>(), b.as<JsonVariantConst>()));
  b["z"][0] = 1;
  assert(!equal(a.as<JsonVariantConst>(), b.as<JsonVariantConst>()));
  a.set(1.2345678901234567);
  auto encoded = json(a.as<JsonVariantConst>());
  assert(parse(b, encoded));
  assert(a.as<double>() == b.as<double>());
  a.set(9007199254740992.0);
  assert(!value(a.as<JsonVariantConst>(), 100));
  a.set(-0.0);
  assert(json(a.as<JsonVariantConst>()) == "0");
  a.set(INFINITY);
  assert(!value(a.as<JsonVariantConst>(), 100));
  a.set("123456789");
  assert(!value(a.as<JsonVariantConst>(), 10));
  assert(value(a.as<JsonVariantConst>(), 11));
  assert(!deserializeJson(a, R"({"a\u0000b":1,"a":2})"));
  assert(!deserializeJson(b, R"({"a":2,"a\u0000b":1})"));
  assert(equal(a.as<JsonVariantConst>(), b.as<JsonVariantConst>()));
  assert(json(a.as<JsonVariantConst>()).find("\\u0000") != std::string::npos);
  std::string nested(34, '[');
  nested += "0";
  nested += std::string(34, ']');
  assert(!deserializeJson(a, nested, DeserializationOption::NestingLimit(40)));
  assert(!value(a.as<JsonVariantConst>(), 1000));

  for (const char *raw :
       {"4.9406564584124654e-324", "1e-300", "1.7976931348623157e308", "-0",
        "0.10000000000000001"}) {
    assert(parse(a, raw));
    assert(a.as<double>() == strtod(raw, nullptr));
  }
  assert(parse(
      a,
      R"({"escaped\"key":{"nul\u0000key":[1.2345678901234567,"string \\ \" [] {}",-2.3456789012345678e-100]}})"));
  assert(a["escaped\"key"][JsonString("nul\0key", 7)][0].as<double>() ==
         1.2345678901234567);
  for (const char *raw : {"{", "[", "{foo:1}", "{'a':1}", "[1,]", "[1]junk",
                          "true false", "\"unterminated"})
    assert(!parse(a, raw));

  assert(parse(a, R"({"a":1.2345678901234567,"a":{"b":2.3456789012345678}})"));
  assert(a["a"]["b"].as<double>() == 2.3456789012345678);
  assert(parse(a, R"({"a":{"b":2.3456789012345678},"a":1.2345678901234567})"));
  assert(a["a"].as<double>() == 1.2345678901234567);
  JsonDocument report, clean;
  report["instanceId"] = "peer";
  report["connection"] = "connected";
  report["variables"] = 1;
  report["ignored"] = 2;
  assert(status(report.as<JsonVariantConst>(), "peer", clean));
  assert(clean["ignored"].isUnbound());
  report["variables"] = -1;
  assert(!status(report.as<JsonVariantConst>(), "peer", clean));
  std::cout << "Protocol checks passed\n";
}
