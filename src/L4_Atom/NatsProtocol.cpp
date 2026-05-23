#include "NatsProtocol.h"

#include <stdio.h>
#include <string.h>

namespace {

bool parseBoolField(const char* json, const char* key, bool& value) {
  const char* match = strstr(json, key);
  if (match == nullptr) {
    return false;
  }
  match += strlen(key);
  if (strncmp(match, "true", 4) == 0) {
    value = true;
    return true;
  }
  if (strncmp(match, "false", 5) == 0) {
    value = false;
    return true;
  }
  return false;
}

bool parseStringField(const char* json, const char* key, char* output, size_t outputSize) {
  const char* match = strstr(json, key);
  if (match == nullptr) {
    return false;
  }
  match += strlen(key);
  const char* end = strchr(match, '"');
  if (end == nullptr) {
    return false;
  }
  const size_t length = static_cast<size_t>(end - match);
  if (length + 1 > outputSize) {
    return false;
  }
  memcpy(output, match, length);
  output[length] = '\0';
  return true;
}

}  // namespace

namespace KinopioNatsProtocol {

bool parseInfoJson(const char* json, NatsServerInfo& info) {
  if (json == nullptr) {
    return false;
  }
  parseBoolField(json, "\"tls_required\":", info.tlsRequired);
  parseBoolField(json, "\"auth_required\":", info.authRequired);
  parseBoolField(json, "\"headers\":", info.headers);
  info.noncePresent = parseStringField(json, "\"nonce\":\"", info.nonce, sizeof(info.nonce));
  return true;
}

bool readLine(Client& client, FixedBuffer<KINOPIO_MAX_LINE_LENGTH>& lineBuffer) {
  while (client.available() > 0) {
    const int value = client.read();
    if (value < 0) {
      return false;
    }
    const char ch = static_cast<char>(value);
    if (ch == '\r') {
      continue;
    }
    if (ch == '\n') {
      return lineBuffer.length() > 0;
    }
    if (!lineBuffer.push(ch)) {
      lineBuffer.reset();
      return false;
    }
  }
  return false;
}

bool parseLine(const char* line, NatsMessageFrame& frame) {
  frame = NatsMessageFrame();
  if (line == nullptr || line[0] == '\0') {
    return false;
  }

  if (strcmp(line, "PING") == 0) {
    frame.op = NatsOp::Ping;
    return true;
  }
  if (strcmp(line, "PONG") == 0) {
    frame.op = NatsOp::Pong;
    return true;
  }
  if (strcmp(line, "+OK") == 0) {
    frame.op = NatsOp::Ok;
    return true;
  }
  if (strncmp(line, "-ERR ", 5) == 0) {
    frame.op = NatsOp::Error;
    strncpy(frame.errorText, line + 5, sizeof(frame.errorText) - 1);
    frame.errorText[sizeof(frame.errorText) - 1] = '\0';
    return true;
  }
  if (strncmp(line, "INFO ", 5) == 0) {
    frame.op = NatsOp::Info;
    return parseInfoJson(line + 5, frame.info);
  }
  if (strncmp(line, "MSG ", 4) == 0) {
    frame.op = NatsOp::Message;
    int sid = 0;
    int payloadSize = 0;
    char subject[KINOPIO_MAX_SUBJECT_LENGTH + 1] = {0};
    char reply[KINOPIO_MAX_SUBJECT_LENGTH + 1] = {0};
    int fields = sscanf(line, "MSG %128s %d %128s %d", subject, &sid, reply, &payloadSize);
    if (fields == 3) {
      reply[0] = '\0';
      payloadSize = atoi(strrchr(line, ' ') + 1);
    }
    if (fields != 3 && fields != 4) {
      return false;
    }
    if (sid <= 0 || payloadSize < 0 || payloadSize > static_cast<int>(KINOPIO_MAX_PAYLOAD_LENGTH)) {
      return false;
    }
    frame.sid = static_cast<uint16_t>(sid);
    frame.payloadLength = static_cast<uint16_t>(payloadSize);
    strncpy(frame.subject, subject, sizeof(frame.subject) - 1);
    frame.subject[sizeof(frame.subject) - 1] = '\0';
    if (fields == 4) {
      strncpy(frame.replyTo, reply, sizeof(frame.replyTo) - 1);
      frame.replyTo[sizeof(frame.replyTo) - 1] = '\0';
    }
    return true;
  }
  return false;
}

bool readMessagePayload(Client& client, NatsMessageFrame& frame, uint32_t timeoutMs) {
  if (!KinopioClientIo::readExact(client, frame.payload, frame.payloadLength, timeoutMs)) {
    return false;
  }
  frame.payload[frame.payloadLength] = '\0';
  uint8_t crlf[2] = {0};
  return KinopioClientIo::readExact(client, crlf, sizeof(crlf), timeoutMs) && crlf[0] == '\r' && crlf[1] == '\n';
}

bool writeConnect(Client& client, const char* json, uint32_t timeoutMs) {
  char buffer[KINOPIO_MAX_LINE_LENGTH] = {0};
  const int written = snprintf(buffer, sizeof(buffer), "CONNECT %s\r\n", json);
  return written > 0 && static_cast<size_t>(written) < sizeof(buffer) &&
         KinopioClientIo::writeAll(client, reinterpret_cast<const uint8_t*>(buffer), static_cast<size_t>(written), timeoutMs);
}

bool writePing(Client& client, uint32_t timeoutMs) {
  static const char kPing[] = "PING\r\n";
  return KinopioClientIo::writeAll(client, reinterpret_cast<const uint8_t*>(kPing), sizeof(kPing) - 1, timeoutMs);
}

bool writePong(Client& client, uint32_t timeoutMs) {
  static const char kPong[] = "PONG\r\n";
  return KinopioClientIo::writeAll(client, reinterpret_cast<const uint8_t*>(kPong), sizeof(kPong) - 1, timeoutMs);
}

bool writeSub(Client& client, const char* subject, uint16_t sid, const char* queue, uint32_t timeoutMs) {
  char buffer[KINOPIO_MAX_LINE_LENGTH] = {0};
  const int written = queue != nullptr && queue[0] != '\0'
                          ? snprintf(buffer, sizeof(buffer), "SUB %s %s %u\r\n", subject, queue, static_cast<unsigned>(sid))
                          : snprintf(buffer, sizeof(buffer), "SUB %s %u\r\n", subject, static_cast<unsigned>(sid));
  return written > 0 && static_cast<size_t>(written) < sizeof(buffer) &&
         KinopioClientIo::writeAll(client, reinterpret_cast<const uint8_t*>(buffer), static_cast<size_t>(written), timeoutMs);
}

bool writeUnsub(Client& client, uint16_t sid, uint32_t timeoutMs) {
  char buffer[32] = {0};
  const int written = snprintf(buffer, sizeof(buffer), "UNSUB %u\r\n", static_cast<unsigned>(sid));
  return written > 0 && static_cast<size_t>(written) < sizeof(buffer) &&
         KinopioClientIo::writeAll(client, reinterpret_cast<const uint8_t*>(buffer), static_cast<size_t>(written), timeoutMs);
}

bool writePub(Client& client, const char* subject, const char* replyTo, const uint8_t* payload, size_t length, uint32_t timeoutMs) {
  char header[KINOPIO_MAX_LINE_LENGTH] = {0};
  const int headerLength = replyTo != nullptr && replyTo[0] != '\0'
                               ? snprintf(header, sizeof(header), "PUB %s %s %u\r\n", subject, replyTo, static_cast<unsigned>(length))
                               : snprintf(header, sizeof(header), "PUB %s %u\r\n", subject, static_cast<unsigned>(length));
  if (headerLength <= 0 || static_cast<size_t>(headerLength) >= sizeof(header)) {
    return false;
  }
  if (!KinopioClientIo::writeAll(client, reinterpret_cast<const uint8_t*>(header), static_cast<size_t>(headerLength), timeoutMs)) {
    return false;
  }
  if (!KinopioClientIo::writeAll(client, payload, length, timeoutMs)) {
    return false;
  }
  static const char kCrlf[] = "\r\n";
  return KinopioClientIo::writeAll(client, reinterpret_cast<const uint8_t*>(kCrlf), sizeof(kCrlf) - 1, timeoutMs);
}

}  // namespace KinopioNatsProtocol
