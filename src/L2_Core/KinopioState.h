#ifndef KINOPIO_L2_CORE_KINOPIOSTATE_H
#define KINOPIO_L2_CORE_KINOPIOSTATE_H

#include <Arduino.h>

enum class KinopioError : uint8_t {
  None = 0,
  InvalidArgument = 1,
  Network = 2,
  Protocol = 3,
  Timeout = 4,
  Auth = 5,
  Json = 6,
  Capacity = 7,
  Unsupported = 8,
  State = 9,
};

enum class KinopioConnectionState : uint8_t {
  Idle = 0,
  Connecting = 1,
  Connected = 2,
  WaitingReconnect = 3,
};

struct KinopioErrorState {
  KinopioError code = KinopioError::None;
  char message[128] = {0};
};

#endif
