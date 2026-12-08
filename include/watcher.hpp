#pragma once

#include <atomic>
#include <chrono>
#include <map>
#include <string>

#include "organizer.hpp"

namespace orgit {

// Watches Organizer::config().watch_dir with inotify and organizes files once
// they are fully written (IN_CLOSE_WRITE) or atomically renamed into place
// (IN_MOVED_TO, how browsers finish *.part / *.crdownload files) and have been
// quiet for `settle`.
class Watcher {
public:
    explicit Watcher(const Organizer& organizer);
    ~Watcher();
    Watcher(const Watcher&) = delete;
    Watcher& operator=(const Watcher&) = delete;

    // Blocks until request_stop() is called. Throws std::runtime_error on a
    // fatal error (cannot watch directory, watched directory removed, ...).
    void run();

    // Async-signal-safe; callable from any thread or a signal handler.
    void request_stop() noexcept;

    // True once the inotify watch is established (useful for tests).
    bool ready() const noexcept { return ready_.load(); }

private:
    using Clock = std::chrono::steady_clock;

    void handle_events();
    void flush_due(Clock::time_point now);
    std::chrono::milliseconds remaining_settle(const std::filesystem::path& file) const;

    const Organizer& organizer_;
    int inotify_fd_ = -1;
    int stop_fd_ = -1;  // eventfd
    int watch_ = -1;
    std::atomic<bool> ready_{false};
    std::map<std::string, Clock::time_point> pending_;  // file name -> earliest processing time
};

}  // namespace orgit
