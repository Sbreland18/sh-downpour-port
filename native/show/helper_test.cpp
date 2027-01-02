// The thread that loads while a window goes on (loading_picture.h).

#include "loading_picture.h"

#include <atomic>
#include <cstdio>
#include <stdexcept>
#include <string>
#include <thread>

int main()
{
    int failures = 0;
    const auto expect = [&](bool ok, const char* what) {
        std::printf("%s: %s\n", ok ? "ok  " : "FAIL", what);
        failures += !ok;
    };
    std::atomic<bool> go = false;
    std::atomic<int> done = 0;
    {
        Native::Show::Helper helper;
        expect(helper.Done(0), "it has nothing to do");
        std::thread::id where;
        helper.Begin([&] {
            where = std::this_thread::get_id();
            go.wait(false);
            done++;
        });
        expect(!helper.Done(0) && !helper.Done(0.01f) && done == 0, "it is busy");
        go = true, go.notify_all();
        while (!helper.Done(1))
            ;
        expect(done == 1 && where != std::this_thread::get_id(), "and then done, on a thread of its own");
        helper.Begin([] { throw std::runtime_error("nothing there"); });
        std::string why;
        try
        {
            while (!helper.Done(1))
                ;
        }
        catch (const std::runtime_error& e)
        {
            why = e.what();
        }
        expect(why == "nothing there" && helper.Done(0), "what went wrong is told once");
        helper.Begin([&] { done++; });
    }
    expect(done == 2, "it finishes what it has begun");
    std::printf("%d failures\n", failures);
    return failures != 0;
}
