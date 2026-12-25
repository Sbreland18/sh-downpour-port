#pragma once
// First-fit range allocator over a 32-bit address range (used for the guest virtual heap
// and for guest physical memory). Thread-safe. Tracks free ranges and live allocations.

#include <cstdint>
#include <iterator>
#include <map>
#include <mutex>

class RangeHeap
{
public:
    RangeHeap(uint32_t begin, uint32_t end) : m_free{{begin, end - begin}} {}

    // First fit inside [lo, hi] (hi = highest allowed byte address). False on failure.
    bool Alloc(uint32_t size, uint32_t align, uint32_t lo, uint32_t hi, uint32_t* out)
    {
        std::lock_guard lock(m_mutex);
        for (auto it = m_free.begin(); it != m_free.end(); ++it)
        {
            uint64_t start = it->first;
            const uint64_t end = uint64_t(it->first) + it->second;
            if (start < lo)
                start = lo;
            const uint64_t addr = (start + align - 1) & ~uint64_t(align - 1);
            if (addr + size > end || addr + size - 1 > hi)
                continue;
            Carve(it, uint32_t(addr), size);
            *out = uint32_t(addr);
            return true;
        }
        return false;
    }

    bool AllocAt(uint32_t addr, uint32_t size)
    {
        std::lock_guard lock(m_mutex);
        auto it = m_free.upper_bound(addr);
        if (it == m_free.begin())
            return false;
        --it;
        if (uint64_t(addr) + size > uint64_t(it->first) + it->second)
            return false;
        Carve(it, addr, size);
        return true;
    }

    // Returns the size freed, 0 if `addr` is not an allocation start.
    uint32_t Free(uint32_t addr)
    {
        std::lock_guard lock(m_mutex);
        auto a = m_allocs.find(addr);
        if (a == m_allocs.end())
            return 0;
        const uint32_t size = a->second;
        m_allocs.erase(a);
        auto [it, inserted] = m_free.emplace(addr, size);
        auto next = std::next(it);
        if (next != m_free.end() && uint64_t(it->first) + it->second == next->first)
        {
            it->second += next->second;
            m_free.erase(next);
        }
        if (it != m_free.begin())
        {
            auto prev = std::prev(it);
            if (uint64_t(prev->first) + prev->second == it->first)
            {
                prev->second += it->second;
                m_free.erase(it);
            }
        }
        return size;
    }

    // Total bytes of live allocations.
    uint64_t UsedBytes()
    {
        std::lock_guard lock(m_mutex);
        uint64_t used = 0;
        for (const auto& a : m_allocs)
            used += a.second;
        return used;
    }

    bool Find(uint32_t addr, uint32_t* start, uint32_t* size)
    {
        std::lock_guard lock(m_mutex);
        auto it = m_allocs.upper_bound(addr);
        if (it == m_allocs.begin())
            return false;
        --it;
        if (addr >= uint64_t(it->first) + it->second)
            return false;
        *start = it->first;
        *size = it->second;
        return true;
    }

private:
    void Carve(std::map<uint32_t, uint32_t>::iterator it, uint32_t addr, uint32_t size)
    {
        const uint32_t start = it->first;
        const uint64_t end = uint64_t(it->first) + it->second;
        m_free.erase(it);
        if (addr > start)
            m_free.emplace(start, addr - start);
        if (uint64_t(addr) + size < end)
            m_free.emplace(addr + size, uint32_t(end - (uint64_t(addr) + size)));
        m_allocs.emplace(addr, size);
    }

    std::mutex m_mutex;
    std::map<uint32_t, uint32_t> m_free;
    std::map<uint32_t, uint32_t> m_allocs;
};
