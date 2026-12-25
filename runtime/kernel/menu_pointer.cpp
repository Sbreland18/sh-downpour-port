#include "menu_pointer.h"

#include <mutex>

namespace
{
    std::mutex g_mutex;
    std::vector<Port::MenuPointer::Hit> g_hits;
    float g_w = 0, g_h = 0;
}

namespace Port::MenuPointer
{
    void SetHits(std::vector<Hit> hits, float display_w, float display_h)
    {
        std::lock_guard lock(g_mutex);
        g_hits = std::move(hits);
        g_w = display_w, g_h = display_h;
    }

    void Clear()
    {
        std::lock_guard lock(g_mutex);
        g_hits.clear();
    }

    bool Find(float fx, float fy, Hit& out)
    {
        std::lock_guard lock(g_mutex);
        const float x = fx * g_w, y = fy * g_h;
        for (auto it = g_hits.rbegin(); it != g_hits.rend(); ++it)
            if (x >= it->x0 && x < it->x1 && y >= it->y0 && y < it->y1)
            {
                out = *it;
                return true;
            }
        return false;
    }
}
