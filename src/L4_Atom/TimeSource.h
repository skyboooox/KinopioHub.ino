#ifndef KINOPIO_L4_ATOM_TIMESOURCE_H
#define KINOPIO_L4_ATOM_TIMESOURCE_H

#include "Esp32Platform.h"

namespace KinopioTimeSource {

inline uint32_t nowMs() {
  return KinopioPlatform::monotonicMillis();
}

inline bool expired(uint32_t now, uint32_t deadline) {
  return static_cast<int32_t>(now - deadline) >= 0;
}

}  // namespace KinopioTimeSource

#endif
