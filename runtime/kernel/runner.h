#pragma once
// Shared runner code (runner.cpp) for the headless and windowed executables.

#include <cstdint>

namespace Runner
{
    // Parse the command line (options in runner.cpp), open the log, load the title and
    // install the function table and imports. Returns 0 and sets *entry on success, otherwise
    // the process exit code to return. default_timeout_s: watchdog when --timeout is not
    // given (0 = none).
    int Load(int argc, char** argv, const char* runner_name, uint32_t default_timeout_s, uint32_t* entry);
    // Watchdog timeout in milliseconds (INFINITE when 0 was given).
    uint32_t TimeoutMs();
    // Log the watchdog report (threads, --dump values) and exit with code 4.
    [[noreturn]] void ReportTimeoutAndExit();
    // Log the guest main thread's exit; returns the process exit code (0).
    int ReportExit();
}