#ifndef KINOPIO_L3_BUSINESS_KINOPIOSUBJECTS_H
#define KINOPIO_L3_BUSINESS_KINOPIOSUBJECTS_H

#include <Arduino.h>
#include <stdio.h>
#include <string.h>

#include "../L4_Atom/NatsProtocol.h"

namespace KinopioSubjects {

inline bool compose(const char* scope, const char* variable, char* output, size_t outputSize) {
  if (scope == nullptr || variable == nullptr || output == nullptr || outputSize == 0) {
    return false;
  }
  const int written = snprintf(output, outputSize, "%s.%s", scope, variable);
  return written > 0 && static_cast<size_t>(written) < outputSize;
}

inline bool serviceQueue(const char* subject, char* output, size_t outputSize) {
  if (subject == nullptr || output == nullptr || outputSize == 0) {
    return false;
  }
  const int written = snprintf(output, outputSize, "%s.service", subject);
  return written > 0 && static_cast<size_t>(written) < outputSize;
}

inline bool inbox(const char* token, char* output, size_t outputSize) {
  if (token == nullptr || output == nullptr || outputSize == 0) {
    return false;
  }
  const int written = snprintf(output, outputSize, "_INBOX.kinopio.%s", token);
  return written > 0 && static_cast<size_t>(written) < outputSize;
}

}  // namespace KinopioSubjects

#endif
