#pragma once
#include <ArduinoJson.h>
#include <cstddef>
#include <cstdlib>
#include <esp_heap_caps.h>
namespace kinopio {
// Bounds retained JSON plus the simultaneous incoming/merge documents. The
// reserve also leaves room for WiFi, NATS buffers, callbacks and application
// code.
class Memory : public ArduinoJson::Allocator {
  struct alignas(std::max_align_t) Header {
    size_t size;
  };
  size_t used_ = 0, limit_ = 65536;

public:
  void limit(size_t bytes) { limit_ = bytes; }
  size_t used() const { return used_; }
  void *allocate(size_t size) override {
    if (size > SIZE_MAX - sizeof(Header) - 32768)
      return nullptr;
    size_t bytes = size + sizeof(Header);
    if (bytes > limit_ || used_ > limit_ - bytes ||
        heap_caps_get_free_size(MALLOC_CAP_8BIT) < bytes + 32768)
      return nullptr;
    auto h = static_cast<Header *>(std::malloc(sizeof(Header) + size));
    if (!h)
      return nullptr;
    h->size = size;
    used_ += bytes;
    return h + 1;
  }
  void deallocate(void *pointer) override {
    if (!pointer)
      return;
    auto h = static_cast<Header *>(pointer) - 1;
    used_ -= h->size + sizeof(Header);
    std::free(h);
  }
  void *reallocate(void *pointer, size_t size) override {
    if (!pointer)
      return allocate(size);
    if (!size) {
      deallocate(pointer);
      return nullptr;
    }
    if (size > SIZE_MAX - sizeof(Header) - 32768)
      return nullptr;
    auto old = static_cast<Header *>(pointer) - 1;
    size_t before = old->size;
    if (size > before &&
        (size - before > limit_ || used_ > limit_ - (size - before) ||
         heap_caps_get_free_size(MALLOC_CAP_8BIT) < size - before + 32768))
      return nullptr;
    auto h = static_cast<Header *>(std::realloc(old, sizeof(Header) + size));
    if (!h)
      return nullptr;
    h->size = size;
    used_ = used_ - before + size;
    return h + 1;
  }
};
} // namespace kinopio
