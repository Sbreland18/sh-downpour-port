// XXH3 with AVX2 instructions (this file alone is compiled for them, downpour_runtime.cmake): the
// same hash as the baseline build's, about twice as fast on long inputs. Called only when the
// CPU has AVX2 (command_processor_draw.cpp, GuestHash).
#include <cstddef>
#include <cstdint>

#define XXH_INLINE_ALL
#include <xxhash.h>

uint64_t GuestHashAvx2(const uint8_t* data, size_t bytes)
{
    return XXH3_64bits(data, bytes);
}
