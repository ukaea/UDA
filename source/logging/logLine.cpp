#include "logging.h"

#include <chrono>
#include <cstdarg>
#include <cstring>
#include <ctime>
#include <string>

namespace {

const char* base_name(const char* path)
{
    if (path == nullptr) {
        return "";
    }
    const char* base = path;
    for (const char* p = path; *p != '\0'; ++p) {
        if (*p == '/' || *p == '\\') {
            base = p + 1;
        }
    }
    return base;
}

std::string timestamp()
{
    auto now = std::chrono::system_clock::now();
    std::time_t seconds = std::chrono::system_clock::to_time_t(now);
    auto micros = std::chrono::duration_cast<std::chrono::microseconds>(now.time_since_epoch()).count() % 1000000;
    // UTC, as the trailing Z says (earlier versions wrote local time with a Z)
    std::tm utc = {};
#ifdef _WIN32
    gmtime_s(&utc, &seconds);
#else
    gmtime_r(&seconds, &utc);
#endif
    char date[32];
    strftime(date, sizeof(date), "%Y:%m:%dT%H:%M:%S", &utc);
    char result[48];
    snprintf(result, sizeof(result), "%s.%06dZ", date, (int)micros);
    return result;
}

} // namespace

void udaLogLine(LOG_LEVEL mode, const char* file, int line, const char* fmt, ...)
{
    if (mode < udaGetLogLevel() || fmt == nullptr) {
        return;
    }

    va_list args;
    va_start(args, fmt);
    va_list args_copy;
    va_copy(args_copy, args);
    int length = vsnprintf(nullptr, 0, fmt, args_copy);
    va_end(args_copy);
    std::string message(length > 0 ? (size_t)length + 1 : 1, '\0');
    if (length > 0) {
        vsnprintf(&message[0], message.size(), fmt, args);
    }
    va_end(args);
    message.resize(length > 0 ? (size_t)length : 0);

    udaLog(mode, "%s, %s:%d >> %s", timestamp().c_str(), base_name(file), line, message.c_str());
}
