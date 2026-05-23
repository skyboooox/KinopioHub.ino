#ifndef KINOPIO_L3_BUSINESS_SUBSCRIPTIONREGISTRY_H
#define KINOPIO_L3_BUSINESS_SUBSCRIPTIONREGISTRY_H

#include <Arduino.h>
#include <string.h>

#include "../L4_Atom/NatsProtocol.h"

struct KinopioMessageView;
typedef void (*KinopioMessageCallback)(const KinopioMessageView&, void* userData);

struct SubscriptionEntry {
  bool used = false;
  uint16_t sid = 0;
  char subject[KINOPIO_MAX_SUBJECT_LENGTH + 1] = {0};
  char queue[KINOPIO_MAX_QUEUE_LENGTH + 1] = {0};
  KinopioMessageCallback callback = nullptr;
  void* userData = nullptr;
};

class SubscriptionRegistry {
 public:
  bool add(uint8_t capacity,
           SubscriptionEntry* entries,
           uint16_t sid,
           const char* subject,
           const char* queue,
           KinopioMessageCallback callback,
           void* userData) {
    for (uint8_t index = 0; index < capacity; ++index) {
      if (entries[index].used) {
        continue;
      }
      entries[index].used = true;
      entries[index].sid = sid;
      strncpy(entries[index].subject, subject, KINOPIO_MAX_SUBJECT_LENGTH);
      entries[index].subject[KINOPIO_MAX_SUBJECT_LENGTH] = '\0';
      if (queue != nullptr) {
        strncpy(entries[index].queue, queue, KINOPIO_MAX_QUEUE_LENGTH);
        entries[index].queue[KINOPIO_MAX_QUEUE_LENGTH] = '\0';
      } else {
        entries[index].queue[0] = '\0';
      }
      entries[index].callback = callback;
      entries[index].userData = userData;
      return true;
    }
    return false;
  }

  bool remove(uint8_t capacity, SubscriptionEntry* entries, uint16_t sid) {
    for (uint8_t index = 0; index < capacity; ++index) {
      if (!entries[index].used || entries[index].sid != sid) {
        continue;
      }
      entries[index] = SubscriptionEntry();
      return true;
    }
    return false;
  }
};

#endif
