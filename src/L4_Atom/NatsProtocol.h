#ifndef KINOPIO_L4_ATOM_NATSPROTOCOL_H
#define KINOPIO_L4_ATOM_NATSPROTOCOL_H

#include <Arduino.h>
#include <Client.h>

#include "ClientIo.h"
#include "FixedBuffer.h"

static constexpr size_t KINOPIO_MAX_SUBJECT_LENGTH = 128;
static constexpr size_t KINOPIO_MAX_QUEUE_LENGTH = 128;
static constexpr size_t KINOPIO_MAX_LINE_LENGTH = 512;
static constexpr size_t KINOPIO_MAX_PAYLOAD_LENGTH = 1536;

enum class NatsOp : uint8_t {
  None = 0,
  Info = 1,
  Ping = 2,
  Pong = 3,
  Message = 4,
  Ok = 5,
  Error = 6,
};

struct NatsServerInfo {
  bool tlsRequired = false;
  bool authRequired = false;
  bool headers = false;
  bool noncePresent = false;
  char nonce[128] = {0};
};

struct NatsMessageFrame {
  NatsOp op = NatsOp::None;
  char subject[KINOPIO_MAX_SUBJECT_LENGTH + 1] = {0};
  char replyTo[KINOPIO_MAX_SUBJECT_LENGTH + 1] = {0};
  uint16_t sid = 0;
  uint16_t payloadLength = 0;
  uint8_t payload[KINOPIO_MAX_PAYLOAD_LENGTH + 1] = {0};
  char errorText[128] = {0};
  NatsServerInfo info;
};

namespace KinopioNatsProtocol {

bool parseInfoJson(const char* json, NatsServerInfo& info);
bool readLine(Client& client, FixedBuffer<KINOPIO_MAX_LINE_LENGTH>& lineBuffer);
bool parseLine(const char* line, NatsMessageFrame& frame);
bool readMessagePayload(Client& client, NatsMessageFrame& frame, uint32_t timeoutMs);
bool writeConnect(Client& client, const char* json, uint32_t timeoutMs);
bool writePing(Client& client, uint32_t timeoutMs);
bool writePong(Client& client, uint32_t timeoutMs);
bool writeSub(Client& client, const char* subject, uint16_t sid, const char* queue, uint32_t timeoutMs);
bool writeUnsub(Client& client, uint16_t sid, uint32_t timeoutMs);
bool writePub(Client& client, const char* subject, const char* replyTo, const uint8_t* payload, size_t length, uint32_t timeoutMs);

}  // namespace KinopioNatsProtocol

#endif
