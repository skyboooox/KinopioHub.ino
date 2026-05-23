#ifndef KINOPIO_L3_BUSINESS_AUTHPROVIDER_H
#define KINOPIO_L3_BUSINESS_AUTHPROVIDER_H

#include <Arduino.h>
#include <stdio.h>
#include <string.h>

#include "../L2_Core/KinopioConfig.h"
#include "../L2_Core/KinopioState.h"
#include "../L4_Atom/NKeySigner.h"
#include "../L4_Atom/NatsCredsParser.h"
#include "../L4_Atom/NatsProtocol.h"
#include "../L4_Atom/SubjectValidation.h"

class AuthProvider {
 public:
  bool buildConnectJson(const KinopioHubConfig& config,
                        const NatsServerInfo& info,
                        char* output,
                        size_t outputSize,
                        KinopioErrorState& error) const {
    char authFields[512] = {0};
    switch (config.auth.type) {
      case KinopioAuthType::None:
        break;
      case KinopioAuthType::Token:
        if (!appendQuotedField(authFields, sizeof(authFields), "auth_token", config.auth.tokenValue)) {
          return fail(error, KinopioError::InvalidArgument, "invalid token auth");
        }
        break;
      case KinopioAuthType::UserPass:
        if (!appendQuotedField(authFields, sizeof(authFields), "user", config.auth.user) ||
            !appendQuotedField(authFields, sizeof(authFields), "pass", config.auth.password)) {
          return fail(error, KinopioError::InvalidArgument, "invalid user/pass auth");
        }
        break;
      case KinopioAuthType::NKey:
        if (!buildNkeyFields(config.auth, info, authFields, sizeof(authFields), error)) {
          return false;
        }
        break;
      case KinopioAuthType::Creds:
        if (!buildCredsFields(config.auth, info, authFields, sizeof(authFields), error)) {
          return false;
        }
        break;
      default:
        return fail(error, KinopioError::Unsupported, "unsupported auth type");
    }

    const int written = snprintf(
        output,
        outputSize,
        "{\"verbose\":false,\"pedantic\":false,\"tls_required\":%s,\"name\":\"KinopioHub.ino\",\"lang\":\"arduino\",\"version\":\"0.1.0\",\"protocol\":1,\"echo\":%s%s}",
        config.security == KinopioSecurity::PlainTcp ? "false" : "true",
        config.noEcho ? "false" : "true",
        authFields);
    if (written <= 0 || static_cast<size_t>(written) >= outputSize) {
      return fail(error, KinopioError::Capacity, "connect json overflow");
    }
    return true;
  }

 private:
  static bool fail(KinopioErrorState& error, KinopioError code, const char* message) {
    error.code = code;
    strncpy(error.message, message, sizeof(error.message) - 1);
    error.message[sizeof(error.message) - 1] = '\0';
    return false;
  }

  static bool appendQuotedField(char* buffer, size_t bufferSize, const char* key, const char* value) {
    if (value == nullptr || value[0] == '\0' || KinopioSubjectValidation::hasCrLf(value)) {
      return false;
    }
    const size_t used = strlen(buffer);
    const int written = snprintf(buffer + used, bufferSize - used, ",\"%s\":\"", key);
    if (written <= 0 || static_cast<size_t>(written) >= bufferSize - used) {
      return false;
    }
    size_t offset = used + static_cast<size_t>(written);
    for (const char* cursor = value; *cursor != '\0'; ++cursor) {
      const char ch = *cursor;
      if (offset + 3 >= bufferSize) {
        return false;
      }
      if (ch == '"' || ch == '\\') {
        buffer[offset++] = '\\';
      }
      buffer[offset++] = ch;
    }
    buffer[offset++] = '"';
    buffer[offset] = '\0';
    return true;
  }

  static bool buildNkeyFields(const KinopioAuth& auth,
                              const NatsServerInfo& info,
                              char* buffer,
                              size_t bufferSize,
                              KinopioErrorState& error) {
    if (!info.noncePresent) {
      return fail(error, KinopioError::Auth, "server nonce missing for nkey auth");
    }
    char publicKey[128] = {0};
    const char* effectivePublicKey = auth.publicKey;
    if (effectivePublicKey == nullptr || effectivePublicKey[0] == '\0') {
      if (!KinopioNKeySigner::derivePublicKey(auth.seed, publicKey, sizeof(publicKey))) {
        return fail(error, KinopioError::InvalidArgument, "invalid nkey seed");
      }
      effectivePublicKey = publicKey;
    }
    if (!appendQuotedField(buffer, bufferSize, "nkey", effectivePublicKey)) {
      return fail(error, KinopioError::InvalidArgument, "invalid nkey public key");
    }
    char signature[192] = {0};
    if (!KinopioNKeySigner::signNonceBase64(auth.seed, info.nonce, signature, sizeof(signature))) {
      return fail(error, KinopioError::Auth, "nkey signing failed");
    }
    if (!appendQuotedField(buffer, bufferSize, "sig", signature)) {
      return fail(error, KinopioError::Capacity, "nkey signature overflow");
    }
    return true;
  }

  static bool buildCredsFields(const KinopioAuth& auth,
                               const NatsServerInfo& info,
                               char* buffer,
                               size_t bufferSize,
                               KinopioErrorState& error) {
    KinopioCredsView creds;
    if (!KinopioCredsParser::parse(auth.credsText, creds)) {
      return fail(error, KinopioError::InvalidArgument, "invalid creds format");
    }
    char jwt[512] = {0};
    char seed[128] = {0};
    memcpy(jwt, creds.jwt, creds.jwtLength);
    jwt[creds.jwtLength] = '\0';
    memcpy(seed, creds.seed, creds.seedLength);
    seed[creds.seedLength] = '\0';
    if (!appendQuotedField(buffer, bufferSize, "jwt", jwt)) {
      return fail(error, KinopioError::Capacity, "jwt field overflow");
    }
    KinopioAuth nkeyAuth = KinopioAuth::nkey(nullptr, seed);
    return buildNkeyFields(nkeyAuth, info, buffer, bufferSize, error);
  }
};

#endif
