#ifndef KINOPIO_L4_ATOM_NATSCREDSPARSER_H
#define KINOPIO_L4_ATOM_NATSCREDSPARSER_H

#include <Arduino.h>
#include <string.h>

struct KinopioCredsView {
  const char* jwt = nullptr;
  size_t jwtLength = 0;
  const char* seed = nullptr;
  size_t seedLength = 0;
};

namespace KinopioCredsParser {

inline const char* findMarker(const char* text, const char* marker) {
  if (text == nullptr || marker == nullptr) {
    return nullptr;
  }
  return strstr(text, marker);
}

inline bool parse(const char* credsText, KinopioCredsView& output) {
  static const char* kJwtBegin = "-----BEGIN NATS USER JWT-----";
  static const char* kJwtEnd = "------END NATS USER JWT------";
  static const char* kSeedBegin = "-----BEGIN USER NKEY SEED-----";
  static const char* kSeedEnd = "------END USER NKEY SEED------";

  if (credsText == nullptr) {
    return false;
  }

  const char* jwtBegin = findMarker(credsText, kJwtBegin);
  const char* jwtEnd = findMarker(credsText, kJwtEnd);
  const char* seedBegin = findMarker(credsText, kSeedBegin);
  const char* seedEnd = findMarker(credsText, kSeedEnd);

  if (jwtBegin == nullptr || jwtEnd == nullptr || seedBegin == nullptr || seedEnd == nullptr) {
    return false;
  }

  jwtBegin += strlen(kJwtBegin);
  while (*jwtBegin == '\r' || *jwtBegin == '\n') {
    ++jwtBegin;
  }
  while (*seedBegin != '\0' && *seedBegin != '\n') {
    ++seedBegin;
  }
  while (*seedBegin == '\r' || *seedBegin == '\n') {
    ++seedBegin;
  }

  const char* jwtTrim = jwtEnd;
  while (jwtTrim > jwtBegin && (jwtTrim[-1] == '\r' || jwtTrim[-1] == '\n')) {
    --jwtTrim;
  }
  const char* seedTrim = seedEnd;
  while (seedTrim > seedBegin && (seedTrim[-1] == '\r' || seedTrim[-1] == '\n')) {
    --seedTrim;
  }

  output.jwt = jwtBegin;
  output.jwtLength = static_cast<size_t>(jwtTrim - jwtBegin);
  output.seed = seedBegin;
  output.seedLength = static_cast<size_t>(seedTrim - seedBegin);
  return output.jwtLength > 0 && output.seedLength > 0;
}

}  // namespace KinopioCredsParser

#endif
