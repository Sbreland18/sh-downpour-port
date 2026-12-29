#pragma once
// SHA-1, by which a saved game shows that it is whole.

#include <array>
#include <cstddef>
#include <span>

namespace Native
{
    std::array<std::byte, 20> Sha1(std::span<const std::byte> data);
}
