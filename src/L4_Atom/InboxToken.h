#ifndef KINOPIO_L4_ATOM_INBOXTOKEN_H
#define KINOPIO_L4_ATOM_INBOXTOKEN_H

#include <Arduino.h>
#include <stdio.h>

#include "Esp32Platform.h"

namespace KinopioInboxToken {

inline bool writeToken(char* output, size_t outputSize) {
  if (output == nullptr || outputSize < 17) {
    return false;
  }
  const uint32_t high = KinopioPlatform::random32();
  const uint32_t low = KinopioPlatform::random32();
  snprintf(output, outputSize, "%08lx%08lx", static_cast<unsigned long>(high), static_cast<unsigned long>(low));
  return true;
}

}  // namespace KinopioInboxToken

#endif
