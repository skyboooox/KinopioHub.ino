#ifndef KINOPIO_L4_ATOM_SUBJECTVALIDATION_H
#define KINOPIO_L4_ATOM_SUBJECTVALIDATION_H

#include <Arduino.h>

namespace KinopioSubjectValidation {

inline bool hasCrLf(const char* value) {
  if (value == nullptr) {
    return false;
  }
  for (const char* cursor = value; *cursor != '\0'; ++cursor) {
    if (*cursor == '\r' || *cursor == '\n') {
      return true;
    }
  }
  return false;
}

inline bool isNonEmpty(const char* value) {
  return value != nullptr && value[0] != '\0';
}

inline bool isValidSubject(const char* value) {
  if (!isNonEmpty(value) || hasCrLf(value)) {
    return false;
  }
  bool sawTokenChar = false;
  for (const char* cursor = value; *cursor != '\0'; ++cursor) {
    const char ch = *cursor;
    if (ch == ' ' || ch == '\t') {
      return false;
    }
    if (ch != '.') {
      sawTokenChar = true;
    }
  }
  return sawTokenChar;
}

inline bool isValidQueue(const char* value) {
  if (value == nullptr) {
    return true;
  }
  if (value[0] == '\0' || hasCrLf(value)) {
    return false;
  }
  for (const char* cursor = value; *cursor != '\0'; ++cursor) {
    if (*cursor == ' ' || *cursor == '\t') {
      return false;
    }
  }
  return true;
}

inline bool isLikelyJson(const char* value, size_t length) {
  if (value == nullptr || length == 0) {
    return false;
  }
  size_t first = 0;
  while (first < length && (value[first] == ' ' || value[first] == '\t' || value[first] == '\r' || value[first] == '\n')) {
    ++first;
  }
  if (first >= length) {
    return false;
  }
  size_t last = length;
  while (last > first && (value[last - 1] == ' ' || value[last - 1] == '\t' || value[last - 1] == '\r' || value[last - 1] == '\n')) {
    --last;
  }
  if (last <= first) {
    return false;
  }
  const char firstChar = value[first];
  const char lastChar = value[last - 1];
  if (firstChar == '{' && lastChar == '}') {
    return true;
  }
  if (firstChar == '[' && lastChar == ']') {
    return true;
  }
  if (firstChar == '"' && lastChar == '"') {
    return true;
  }
  if ((firstChar >= '0' && firstChar <= '9') || firstChar == '-' || firstChar == 't' || firstChar == 'f' || firstChar == 'n') {
    return true;
  }
  return false;
}

}  // namespace KinopioSubjectValidation

#endif
