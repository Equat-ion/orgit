#include "log.hpp"

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <string>

namespace orgit::log {
namespace {

std::atomic<Level> g_level{Level::Info};

bool under_journald() {
    static const bool v = std::getenv("JOURNAL_STREAM") != nullptr;
    return v;
}

}  // namespace

void set_level(Level l) { g_level.store(l, std::memory_order_relaxed); }
Level level() { return g_level.load(std::memory_order_relaxed); }

void write(Level l, std::string_view message) {
    std::string line;
    if (under_journald()) {
        // sd-daemon(3) priority prefixes.
        const char* prio = "<6>";
        switch (l) {
            case Level::Debug: prio = "<7>"; break;
            case Level::Info: prio = "<6>"; break;
            case Level::Warn: prio = "<4>"; break;
            case Level::Error: prio = "<3>"; break;
        }
        line = std::string(prio) + std::string(message) + "\n";
    } else {
        const char* tag = "INFO ";
        switch (l) {
            case Level::Debug: tag = "DEBUG"; break;
            case Level::Info: tag = "INFO "; break;
            case Level::Warn: tag = "WARN "; break;
            case Level::Error: tag = "ERROR"; break;
        }
        std::time_t t = std::time(nullptr);
        std::tm tm{};
        localtime_r(&t, &tm);
        char ts[32];
        std::strftime(ts, sizeof ts, "%H:%M:%S", &tm);
        line = std::string(ts) + " " + tag + " " + std::string(message) + "\n";
    }
    std::fwrite(line.data(), 1, line.size(), stderr);
}

}  // namespace orgit::log
