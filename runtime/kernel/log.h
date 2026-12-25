#pragma once
// Categorized logging (CLAUDE.md §9): LOG_<CATEGORY>(SEVERITY, fmt, ...).
// Severities: TRACE, INFO, WARN, ERROR. Output goes to stderr and to the log file
// opened by LogOpenFile (if any), one line per call, flushed immediately.

#include <cstdarg>
#include <cstdio>

enum class LogSeverity { TRACE, INFO, WARN, ERROR };

void LogOpenFile(const char* path);
// Messages below this severity are dropped (default INFO).
void LogSetMinSeverity(LogSeverity severity);
bool LogEnabled(LogSeverity severity);
void LogWrite(const char* category, LogSeverity severity, const char* fmt, ...)
#if defined(__clang__) || defined(__GNUC__)
    __attribute__((format(printf, 3, 4)))
#endif
    ;

#define LOG_CATEGORY_(cat, sev, ...) \
    do { if (LogEnabled(LogSeverity::sev)) LogWrite(cat, LogSeverity::sev, __VA_ARGS__); } while (0)

#define LOG_KERNEL(sev, ...) LOG_CATEGORY_("KERNEL", sev, __VA_ARGS__)
#define LOG_GPU(sev, ...)    LOG_CATEGORY_("GPU",    sev, __VA_ARGS__)
#define LOG_RT(sev, ...)     LOG_CATEGORY_("RT",     sev, __VA_ARGS__)
#define LOG_AUDIO(sev, ...)  LOG_CATEGORY_("AUDIO",  sev, __VA_ARGS__)
#define LOG_INPUT(sev, ...)  LOG_CATEGORY_("INPUT",  sev, __VA_ARGS__)
#define LOG_PATCH(sev, ...)  LOG_CATEGORY_("PATCH",  sev, __VA_ARGS__)
