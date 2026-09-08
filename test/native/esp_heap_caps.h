#pragma once
#include <cstddef>
// Host allocator test controls the native free-heap reading only.
#define MALLOC_CAP_8BIT 1
extern size_t testFreeHeap;
inline size_t heap_caps_get_free_size(int) { return testFreeHeap; }
