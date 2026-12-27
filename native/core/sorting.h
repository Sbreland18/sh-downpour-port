#pragma once
// Sorting that leaves things of the same rank in the order in which the original leaves them.

#include <cstddef>
#include <utility>
#include <vector>

namespace Native
{
    // 82FE5DE0, the C library's qsort: a selection sort for up to eight, else three parts around the middle one.
    // `compare` is over 0 if the first belongs after the second.
    template <typename T, typename Compare>
    void SortAsOriginal(std::vector<T>& list, std::ptrdiff_t low, std::ptrdiff_t high, const Compare& compare)
    {
        const auto at = [&](std::ptrdiff_t i) -> T& { return list[size_t(i)]; };
        const auto order = [&](std::ptrdiff_t a, std::ptrdiff_t b) { return compare(at(a), at(b)); };
        while (high > low)
        {
            if (high - low < 8)
            {
                for (; high > low; high--)
                {
                    std::ptrdiff_t last = low;
                    for (std::ptrdiff_t i = low + 1; i <= high; i++)
                        if (order(i, last) > 0)
                            last = i;
                    if (last != high)
                        std::swap(at(last), at(high));
                }
                return;
            }
            std::ptrdiff_t middle = low + (high - low + 1) / 2;
            if (order(low, middle) > 0)
                std::swap(at(low), at(middle));
            if (order(low, high) > 0)
                std::swap(at(low), at(high));
            if (order(middle, high) > 0)
                std::swap(at(middle), at(high));
            std::ptrdiff_t up = low, down = high;
            for (;;)
            {
                if (middle > up)
                    do
                        up++;
                    while (up < middle && order(up, middle) <= 0);
                if (middle <= up)
                    do
                        up++;
                    while (up <= high && order(up, middle) <= 0);
                do
                    down--;
                while (down > middle && order(down, middle) > 0);
                if (down < up)
                    break;
                if (up != down)
                    std::swap(at(up), at(down));
                if (middle == down)
                    middle = up;
            }
            down++;
            if (middle < down)
                do
                    down--;
                while (down > middle && order(down, middle) == 0);
            if (middle >= down)
                do
                    down--;
                while (down > low && order(down, middle) == 0);
            SortAsOriginal(list, low, down, compare);
            low = up;
        }
    }
    template <typename T, typename Compare>
    void SortAsOriginal(std::vector<T>& list, const Compare& compare)
    {
        SortAsOriginal(list, 0, std::ptrdiff_t(list.size()) - 1, compare);
    }

    // The engine's own sort, as in 82B0C4A8: a selection sort for up to eight, else two parts around the middle one.
    template <typename T, typename Compare>
    void SortAsEngine(std::vector<T>& list, std::ptrdiff_t low, std::ptrdiff_t high, const Compare& compare)
    {
        const auto at = [&](std::ptrdiff_t i) -> T& { return list[size_t(i)]; };
        while (high > low)
        {
            const std::ptrdiff_t count = high - low + 1;
            if (count <= 8)
            {
                for (; high > low; high--)
                {
                    std::ptrdiff_t last = low;
                    for (std::ptrdiff_t i = low + 1; i <= high; i++)
                        if (compare(at(i), at(last)) > 0)
                            last = i;
                    std::swap(at(last), at(high));
                }
                return;
            }
            std::swap(at(low + count / 2), at(low));
            std::ptrdiff_t up = low, down = high + 1;
            for (;;)
            {
                do
                    up++;
                while (up <= high && compare(at(up), at(low)) <= 0);
                do
                    down--;
                while (down > low && compare(at(down), at(low)) >= 0);
                if (up > down)
                    break;
                std::swap(at(up), at(down));
            }
            std::swap(at(low), at(down));
            SortAsEngine(list, low, down - 1, compare);
            low = up;
        }
    }
    template <typename T, typename Compare>
    void SortAsEngine(std::vector<T>& list, const Compare& compare)
    {
        SortAsEngine(list, 0, std::ptrdiff_t(list.size()) - 1, compare);
    }
}
