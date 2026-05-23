#ifndef KINOPIO_L4_ATOM_CLIENTIO_H
#define KINOPIO_L4_ATOM_CLIENTIO_H

#include <Arduino.h>
#include <Client.h>

#include "TimeSource.h"

namespace KinopioClientIo {

inline bool writeAll(Client& client, const uint8_t* data, size_t length, uint32_t timeoutMs) {
  const uint32_t deadline = KinopioTimeSource::nowMs() + timeoutMs;
  size_t written = 0;
  while (written < length) {
    const size_t step = client.write(data + written, length - written);
    if (step == 0) {
      if (!client.connected() || KinopioTimeSource::expired(KinopioTimeSource::nowMs(), deadline)) {
        return false;
      }
      delay(1);
      continue;
    }
    written += step;
  }
  return true;
}

inline bool readExact(Client& client, uint8_t* output, size_t length, uint32_t timeoutMs) {
  const uint32_t deadline = KinopioTimeSource::nowMs() + timeoutMs;
  size_t offset = 0;
  while (offset < length) {
    const int availableBytes = client.available();
    if (availableBytes <= 0) {
      if (!client.connected() || KinopioTimeSource::expired(KinopioTimeSource::nowMs(), deadline)) {
        return false;
      }
      delay(1);
      continue;
    }
    const int value = client.read();
    if (value < 0) {
      if (KinopioTimeSource::expired(KinopioTimeSource::nowMs(), deadline)) {
        return false;
      }
      delay(1);
      continue;
    }
    output[offset++] = static_cast<uint8_t>(value);
  }
  return true;
}

}  // namespace KinopioClientIo

#endif
