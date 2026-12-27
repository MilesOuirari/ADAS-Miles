#ifndef MILES_LOG_HPP
#define MILES_LOG_HPP

namespace miles {

/// Technical messages: logcat on Android, stderr on the desktop. Never positions.
void logInfo(const char* format, ...) __attribute__((format(printf, 1, 2)));
void logError(const char* format, ...) __attribute__((format(printf, 1, 2)));

} // namespace miles

#endif
