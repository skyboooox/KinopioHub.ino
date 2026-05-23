#ifndef KINOPIO_L3_BUSINESS_SERVICEREGISTRY_H
#define KINOPIO_L3_BUSINESS_SERVICEREGISTRY_H

#include <Arduino.h>
#include <string.h>

#include "../L4_Atom/NatsProtocol.h"

class KinopioResponder;
struct KinopioMessageView;
typedef void (*KinopioServiceCallback)(const KinopioMessageView&, KinopioResponder&, void* userData);

struct ServiceEntry {
  bool used = false;
  uint16_t sid = 0;
  char subject[KINOPIO_MAX_SUBJECT_LENGTH + 1] = {0};
  char queue[KINOPIO_MAX_QUEUE_LENGTH + 1] = {0};
  KinopioServiceCallback callback = nullptr;
  void* userData = nullptr;
};

#endif
