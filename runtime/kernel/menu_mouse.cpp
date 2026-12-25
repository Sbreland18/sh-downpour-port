// The mouse in the game's Scaleform menus: the hand-over between the host main thread and the
// game's UI thread (menu_mouse.h).

#include "menu_mouse.h"

#include <array>
#include <atomic>
#include <chrono>
#include <mutex>

namespace Port::MenuMouse
{
    namespace
    {
        constexpr uint32_t kRing = 32;     // events kept (a frame sees a handful)
        constexpr uint32_t kWrappers = 8;  // movie objects followed (the game has three)
        constexpr int64_t kUpNs = 250'000'000;

        std::atomic<bool> g_enabled{true};
        std::atomic<int64_t> g_heartbeat_ns{0};
        std::atomic<bool> g_click{false};
        std::atomic<bool> g_armed{false};

        std::mutex g_mutex;
        std::array<Event, kRing> g_events{};
        uint64_t g_next = 0; // sequence number of the next event
        struct Follower
        {
            uint32_t wrapper = 0;
            uint64_t next = 0;
        };
        std::array<Follower, kWrappers> g_followers{};
        bool g_have_move = false;
        Event g_last_move{};
        Surface g_surface{};
        int64_t g_surface_ns = 0;

        int64_t NowNs()
        {
            return std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
        }

        void Push(const Event& e)
        {
            std::lock_guard lock(g_mutex);
            g_events[g_next % kRing] = e;
            g_next++;
        }
    }

    bool Enabled()
    {
        return g_enabled.load();
    }

    void SetEnabled(bool on)
    {
        g_enabled = on;
    }

    void Move(int32_t x, int32_t y)
    {
        {
            std::lock_guard lock(g_mutex);
            if (g_have_move && g_last_move.x == x && g_last_move.y == y)
                return;
            g_have_move = true;
            g_last_move = {0, x, y};
        }
        Push({0, x, y});
    }

    void Button(bool down)
    {
        Event e;
        {
            std::lock_guard lock(g_mutex);
            e = g_last_move;
        }
        e.kind = down ? 1 : 2;
        Push(e);
    }

    void Heartbeat()
    {
        g_heartbeat_ns = NowNs();
    }

    bool Report(bool on_row)
    {
        if (!g_armed.exchange(false) || !on_row)
            return false;
        g_click = true;
        return true;
    }

    bool TakeClick()
    {
        return g_click.exchange(false);
    }

    bool MenuUp()
    {
        const int64_t beat = g_heartbeat_ns.load();
        return beat != 0 && NowNs() - beat < kUpNs;
    }

    bool LastMove(Event& out)
    {
        std::lock_guard lock(g_mutex);
        out = g_last_move;
        return g_have_move;
    }

    void SetSurface(const Surface& to_picture)
    {
        std::lock_guard lock(g_mutex);
        g_surface = to_picture;
        g_surface_ns = NowNs();
    }

    bool GetSurface(Surface& to_picture)
    {
        std::lock_guard lock(g_mutex);
        to_picture = g_surface;
        return g_surface_ns != 0 && NowNs() - g_surface_ns < kUpNs;
    }

    uint32_t Take(uint32_t wrapper, Event* out, uint32_t max)
    {
        std::lock_guard lock(g_mutex);
        Follower* f = nullptr;
        for (Follower& x : g_followers)
            if (x.wrapper == wrapper)
                f = &x;
        if (f == nullptr)
            for (Follower& x : g_followers)
                if (x.wrapper == 0)
                {
                    // a new movie starts at the cursor's last place
                    f = &x;
                    f->wrapper = wrapper;
                    f->next = g_next;
                    if (g_have_move && max > 0)
                    {
                        out[0] = g_last_move;
                        return 1;
                    }
                    return 0;
                }
        if (f == nullptr)
            return 0;
        if (g_next - f->next > kRing)
            f->next = g_next - kRing; // fell behind: the newest kRing
        uint32_t n = 0;
        // a button change ends the batch: the movie sees each press for at least one frame (it
        // compares the buttons once per advance, so a down and up together would be lost). A press waits for
        // the frame after a move: with it, it would go to the button the cursor was on before.
        while (f->next < g_next && n < max)
        {
            if (n > 0 && g_events[f->next % kRing].kind == 1)
                break;
            out[n] = g_events[f->next++ % kRing];
            if (out[n++].kind != 0)
            {
                if (out[n - 1].kind == 1)
                    g_armed = true; // the next report says whether the press was on a row
                break;
            }
        }
        return n;
    }
}
