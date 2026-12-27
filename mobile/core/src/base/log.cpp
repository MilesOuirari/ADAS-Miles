#include "miles/log.hpp"
#include <cstdarg>
#include <cstdio>
#ifdef __ANDROID__
#include <android/log.h>
#endif

namespace miles {
namespace {
void write(bool error, const char* format, va_list args) {
#ifdef __ANDROID__
    __android_log_vprint(error ? ANDROID_LOG_ERROR : ANDROID_LOG_INFO, "MilesCore", format, args);
#else
    std::fputs(error ? "[core] ERROR " : "[core] ", stderr);
    std::vfprintf(stderr, format, args);
    std::fputc('\n', stderr);
#endif
}
} // namespace

void logInfo(const char* format, ...)  { va_list a; va_start(a, format); write(false, format, a); va_end(a); }
void logError(const char* format, ...) { va_list a; va_start(a, format); write(true, format, a); va_end(a); }

} // namespace miles
