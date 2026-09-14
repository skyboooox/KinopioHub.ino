#pragma once
#include <cstddef>
#include <cstdint>
inline uint32_t esp_random() { static uint32_t id=0;return ++id; }
inline void esp_fill_random(void* buffer,size_t size) {auto bytes=static_cast<uint8_t*>(buffer);while(size--)*bytes++=esp_random();}
