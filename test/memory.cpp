#include "../src/core/Memory.h"
#include <cassert>
#include <cstring>
#include <iostream>
size_t testFreeHeap = 1024 * 1024;
int main() {
  kinopio::Memory memory;
  memory.limit(128);
  void *p = memory.allocate(32);
  assert(p);
  size_t count = memory.used();
  assert(count > 32);
  memset(p, 7, 32);
  assert(!memory.allocate(128));
  assert(memory.used() == count);
  assert(!memory.reallocate(p, 129));
  assert(static_cast<unsigned char *>(p)[0] == 7);
  assert(memory.used() == count);
  p = memory.reallocate(p, 16);
  assert(p);
  assert(memory.used() == count - 16);
  memory.deallocate(p);
  assert(memory.used() == 0);
  assert(!memory.allocate(SIZE_MAX));
  testFreeHeap = 32768;
  assert(!memory.allocate(1));
  testFreeHeap = 1024 * 1024;
  memory.limit(8192);
  {
    JsonDocument document(&memory);
    for (int i = 0; i < 100; i++)
      document["a"].add(i);
    assert(!document.overflowed());
    assert(memory.used() > 0);
    document.shrinkToFit();
  }
  assert(memory.used() == 0);
  memory.limit(128);
  {
    JsonDocument document(&memory);
    document["a"] = "cannot allocate a pool";
    assert(document.overflowed());
  }
  assert(memory.used() == 0);
  std::cout << "Memory checks passed\n";
}
