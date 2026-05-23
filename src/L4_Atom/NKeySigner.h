#ifndef KINOPIO_L4_ATOM_NKEYSIGNER_H
#define KINOPIO_L4_ATOM_NKEYSIGNER_H

#include <Arduino.h>

namespace KinopioNKeySigner {

bool derivePublicKey(const char* encodedSeed, char* output, size_t outputSize);
bool signNonceBase64(const char* encodedSeed, const char* nonce, char* output, size_t outputSize);

}  // namespace KinopioNKeySigner

#endif
