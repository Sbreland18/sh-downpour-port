#include "log.h"

#include <atomic>
#include <chrono>
#include <mutex>

#ifdef _WIN32
#include <share.h>
#endif

namespace
{
    std::mutex g_log_mutex;
    FILE* g_log_file = nullptr;
    std::atomic<int> g_min_severity{int(LogSeverity::INFO)};
    const auto g_start = std::chrono::steady_clock::now();

    const char* SeverityName(LogSeverity s)
    {
        switch (s)
        {
        case LogSeverity::TRACE: return "TRACE";
        case LogSeverity::INFO:  return "INFO ";
        case LogSeverity::WARN:  return "WARN ";
        case LogSeverity::ERROR: return "ERROR";
        }
        return "?????";
    }
}

void LogOpenFile(const char* path)
{
    std::lock_guard lock(g_log_mutex);
    if (g_log_file != nullptr)
        fclose(g_log_file);
    g_log_file = nullptr;
#ifdef _WIN32
    // Shared for reading, so the log can be followed (or a test script can wait for a line)
    // while the game runs; fopen_s would open it unshared.
    g_log_file = _fsopen(path, "w", _SH_DENYWR);
#else
    g_log_file = fopen(path, "w");
#endif
}

void LogSetMinSeverity(LogSeverity severity)
{
    g_min_severity = int(severity);
}

bool LogEnabled(LogSeverity severity)
{
    return int(severity) >= g_min_severity.load(std::memory_order_relaxed);
}

void LogWrite(const char* category, LogSeverity severity, const char* fmt, ...)
{
    char message[1024];
    va_list args;
    va_start(args, fmt);
    vsnprintf(message, sizeof(message), fmt, args);
    va_end(args);

    const double t = std::chrono::duration<double>(std::chrono::steady_clock::now() - g_start).count();

    std::lock_guard lock(g_log_mutex);
    fprintf(stderr, "[%9.4f] [%-6s] %s %s\n", t, category, SeverityName(severity), message);
    if (g_log_file != nullptr)
    {
        fprintf(g_log_file, "[%9.4f] [%-6s] %s %s\n", t, category, SeverityName(severity), message);
        fflush(g_log_file);
    }
}
