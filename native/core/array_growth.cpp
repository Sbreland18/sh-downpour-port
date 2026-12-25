#include "array_growth.h"

namespace Native
{
    int32_t ArrayCapacityFor(int32_t count, int32_t capacity, int32_t element_size)
    {
        constexpr uint32_t kMuchUnusedBytes = 16384;
        constexpr uint32_t kFewUnusedElements = 64;

        if (count >= capacity)
        {
            if (count <= 0)
                return 0;
            const auto grown = int32_t(uint32_t(count) * 3); // wraps like the original for absurd sizes
            return int32_t(uint32_t(grown / 8) + uint32_t(count) + 16);
        }
        const uint32_t unused = uint32_t(capacity) - uint32_t(count);
        const bool many_bytes = unused * uint32_t(element_size) >= kMuchUnusedBytes;
        const bool large_share = int32_t(uint32_t(count) * 3) < int32_t(uint32_t(capacity) * 2);
        if ((many_bytes || large_share) && (unused > kFewUnusedElements || count == 0))
            return count;
        return capacity;
    }
}
