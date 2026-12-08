#pragma once

#include <format>
#include <string_view>
#include <utility>

namespace orgit::log {

enum class Level { Debug = 0, Info, Warn, Error };

void set_level(Level level);
Level level();

// Writes one line to stderr. When running under journald (JOURNAL_STREAM is
// set) a syslog priority prefix is used so `journalctl -p` filtering works;
// otherwise a human friendly timestamp + level tag is emitted.
void write(Level level, std::string_view message);

template <class... Args>
void debug(std::format_string<Args...> fmt, Args&&... args) {
    if (level() <= Level::Debug) write(Level::Debug, std::format(fmt, std::forward<Args>(args)...));
}
template <class... Args>
void info(std::format_string<Args...> fmt, Args&&... args) {
    if (level() <= Level::Info) write(Level::Info, std::format(fmt, std::forward<Args>(args)...));
}
template <class... Args>
void warn(std::format_string<Args...> fmt, Args&&... args) {
    if (level() <= Level::Warn) write(Level::Warn, std::format(fmt, std::forward<Args>(args)...));
}
template <class... Args>
void error(std::format_string<Args...> fmt, Args&&... args) {
    write(Level::Error, std::format(fmt, std::forward<Args>(args)...));
}

}  // namespace orgit::log
