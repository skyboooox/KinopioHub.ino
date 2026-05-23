#ifndef KINOPIO_L3_BUSINESS_REQUESTREGISTRY_H
#define KINOPIO_L3_BUSINESS_REQUESTREGISTRY_H

#include <Arduino.h>
#include <string.h>

#include "../L4_Atom/NatsProtocol.h"

struct KinopioMessageView;
typedef void (*KinopioReplyCallback)(const KinopioMessageView&, void* userData);

struct RequestEntry {
  bool used = false;
  uint16_t sid = 0;
  uint32_t deadlineMs = 0;
  char inbox[KINOPIO_MAX_SUBJECT_LENGTH + 1] = {0};
  KinopioReplyCallback callback = nullptr;
  void* userData = nullptr;
};

#endif
