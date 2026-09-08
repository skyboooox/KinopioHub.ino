#pragma once
#include <ArduinoJson.h>
#include <string>
namespace kinopio {
namespace protocol {
bool parse(JsonDocument &document, const std::string &text,
           unsigned depth = 36);
bool status(JsonVariantConst input, const std::string &id,
            JsonDocument &output);
bool name(const std::string &s);
bool value(JsonVariantConst v, size_t maxBytes);
bool equal(JsonVariantConst a, JsonVariantConst b);
bool version(const std::string &counter, const std::string &writer);
int compare(const std::string &a, const std::string &b);
std::string increment(std::string n);
std::string token(const std::string &s);
std::string json(JsonVariantConst v);
} // namespace protocol
} // namespace kinopio
