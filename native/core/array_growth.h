#pragma once
// How far the engine over-allocates its growing lists.

#include <cstdint>

namespace Native
{
    // Capacity to keep for a list of `count` elements that has room for `capacity`.
    // Growing adds three eighths and 16. Shrinking gives memory back only when much is unused: at least
    // 16 KB or more than a third of the list, and then more than 64 elements (or the list is empty).
    int32_t ArrayCapacityFor(int32_t count, int32_t capacity, int32_t element_size);
}
