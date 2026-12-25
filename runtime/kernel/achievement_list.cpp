// The achievement list's state (see achievement_list.h).
#include "achievement_list.h"

#include "game_pause.h"
#include "log.h"
#include "photo_mode.h"

#include <atomic>
#include <climits>

namespace
{
    std::atomic<bool> g_open{false};
    std::atomic<int> g_selected{0};
    std::atomic<void (*)()> g_on_closed{nullptr}; // set while the title's call has it open
}

namespace Port::AchievementList
{
    void RequestToggle()
    {
        if (!g_open)
        {
            if (Port::Photo::Active())
            {
                LOG_PATCH(INFO, "Achievement list: not in Photo Mode");
                return;
            }
            g_open = true;
            Kernel::SetClocksStopped(true);
            LOG_PATCH(INFO, "Achievement list: open (world frozen)");
        }
        else
        {
            g_open = false;
            Kernel::SetClocksStopped(false);
            LOG_PATCH(INFO, "Achievement list: closed");
            if (auto* on_closed = g_on_closed.exchange(nullptr))
                on_closed();
        }
    }

    bool OpenForTitle(void (*on_closed)())
    {
        if (Port::Photo::Active())
            return false;
        bool expected = false;
        if (!g_open.compare_exchange_strong(expected, true))
            return false;
        g_on_closed = on_closed;
        Kernel::SetClocksStopped(true);
        LOG_PATCH(INFO, "Achievement list: opened by the title (world frozen)");
        return true;
    }

    bool IsOpen()
    {
        return g_open.load(std::memory_order_relaxed);
    }

    void Move(int rows)
    {
        const long long next = (long long)g_selected.load() + rows;
        g_selected = int(next < 0 ? 0 : next > INT_MAX / 2 ? INT_MAX / 2 : next);
    }

    int Selected()
    {
        return g_selected.load();
    }

    void SetSelected(int row)
    {
        g_selected = row;
    }
}
