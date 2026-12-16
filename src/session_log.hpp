#pragma once

#include "library.hpp"

#include <android/log.h>
#include <pl/Logger.hpp>

#include <cstdarg>
#include <cstdio>
#include <cstdlib>

namespace bematica {

// Keep LeviLauncher's tag and priority while recording the same formatted message on disk.
template <typename... Args>
void logMessage(pl::log::Logger &logger, char level, fmt::format_string<Args...> format, Args &&...args) {
  const auto message = fmt::format(format, std::forward<Args>(args)...);
  if (level == 'W') logger.warn("{}", message);
  else if (level == 'E') logger.error("{}", message);
  else logger.info("{}", message);
  sessionLog().write(level, message);
}

inline void androidInfo(const char *format, ...) __attribute__((format(printf, 1, 2)));
inline void androidInfo(const char *format, ...) {
  va_list args;
  va_start(args, format);
  char *message = nullptr;
  const int n = vasprintf(&message, format, args);
  va_end(args);
  if (n < 0 || !message) return;
  __android_log_print(ANDROID_LOG_INFO, "BE-Matica", "%s", message);
  sessionLog().write('I', std::string_view(message, n));
  std::free(message);
}

}  // namespace bematica
