#ifndef KINOPIO_L4_ATOM_FIXEDBUFFER_H
#define KINOPIO_L4_ATOM_FIXEDBUFFER_H

#include <Arduino.h>
#include <string.h>

template <size_t Capacity>
class FixedBuffer {
 public:
  FixedBuffer() { reset(); }

  void reset() {
    _length = 0;
    _data[0] = '\0';
  }

  bool push(char value) {
    if (_length + 1 >= Capacity) {
      return false;
    }
    _data[_length++] = value;
    _data[_length] = '\0';
    return true;
  }

  bool append(const char* value, size_t length) {
    if (_length + length >= Capacity) {
      return false;
    }
    memcpy(_data + _length, value, length);
    _length += length;
    _data[_length] = '\0';
    return true;
  }

  char* data() { return _data; }
  const char* data() const { return _data; }
  size_t length() const { return _length; }

 private:
  char _data[Capacity];
  size_t _length = 0;
};

#endif
