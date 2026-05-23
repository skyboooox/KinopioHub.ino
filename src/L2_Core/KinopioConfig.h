#ifndef KINOPIO_L2_CORE_KINOPIOCONFIG_H
#define KINOPIO_L2_CORE_KINOPIOCONFIG_H

#include <Arduino.h>

enum class KinopioSecurity : uint8_t {
  TlsVerify = 0,
  PlainTcp = 1,
  TlsInsecureNoVerify = 2,
};

enum class KinopioAuthType : uint8_t {
  None = 0,
  Token = 1,
  UserPass = 2,
  NKey = 3,
  Creds = 4,
};

struct KinopioAuth {
  KinopioAuthType type;
  const char* tokenValue;
  const char* user;
  const char* password;
  const char* publicKey;
  const char* seed;
  const char* credsText;

  static KinopioAuth none() {
    KinopioAuth auth = {};
    auth.type = KinopioAuthType::None;
    return auth;
  }

  static KinopioAuth token(const char* value) {
    KinopioAuth auth = none();
    auth.type = KinopioAuthType::Token;
    auth.tokenValue = value;
    return auth;
  }

  static KinopioAuth userPass(const char* username, const char* pass) {
    KinopioAuth auth = none();
    auth.type = KinopioAuthType::UserPass;
    auth.user = username;
    auth.password = pass;
    return auth;
  }

  static KinopioAuth nkey(const char* key, const char* keySeed) {
    KinopioAuth auth = none();
    auth.type = KinopioAuthType::NKey;
    auth.publicKey = key;
    auth.seed = keySeed;
    return auth;
  }

  static KinopioAuth creds(const char* creds) {
    KinopioAuth auth = none();
    auth.type = KinopioAuthType::Creds;
    auth.credsText = creds;
    return auth;
  }
};

struct KinopioHubConfig {
  KinopioSecurity security = KinopioSecurity::TlsVerify;
  KinopioAuth auth = KinopioAuth::none();
  bool noEcho = false;
  bool validateJson = true;
  bool performanceMode = false;
  uint16_t connectTimeoutMs = 5000;
  uint16_t commandTimeoutMs = 3000;
  uint16_t pingIntervalMs = 3000;
  uint16_t reconnectDelayMs = 1000;
  uint16_t ioTaskStackWords = 24576;
  uint8_t ioTaskPriority = 1;
  int8_t ioTaskCore = -1;
  uint8_t ioTaskDelayMs = 1;
  uint8_t maxOutstandingPings = 3;
  uint8_t maxSubscriptions = 8;
  uint8_t maxRequests = 4;
  uint8_t maxServices = 4;
};

#endif
