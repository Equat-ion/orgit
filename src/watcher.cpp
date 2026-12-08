#include "watcher.hpp"

#include <algorithm>
#include <cerrno>
#include <cstring>
#include <poll.h>
#include <stdexcept>
#include <sys/eventfd.h>
#include <sys/inotify.h>
#include <unistd.h>

#include "log.hpp"

namespace fs = std::filesystem;

namespace orgit {
namespace {

[[noreturn]] void throw_errno(const std::string& what) {
    throw std::runtime_error(what + ": " + std::strerror(errno));
}

}  // namespace

Watcher::Watcher(const Organizer& organizer) : organizer_(organizer) {
    inotify_fd_ = inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
    if (inotify_fd_ < 0) throw_errno("inotify_init1");
    stop_fd_ = eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC);
    if (stop_fd_ < 0) {
        int e = errno;
        close(inotify_fd_);
        errno = e;
        throw_errno("eventfd");
    }
}

Watcher::~Watcher() {
    if (inotify_fd_ >= 0) close(inotify_fd_);
    if (stop_fd_ >= 0) close(stop_fd_);
}

void Watcher::request_stop() noexcept {
    const uint64_t one = 1;
    ssize_t r = write(stop_fd_, &one, sizeof one);
    (void)r;
}

std::chrono::milliseconds Watcher::remaining_settle(const fs::path& file) const {
    std::error_code ec;
    auto mtime = fs::last_write_time(file, ec);
    if (ec) return std::chrono::milliseconds(0);
    auto age = std::chrono::system_clock::now() - std::chrono::clock_cast<std::chrono::system_clock>(mtime);
    if (age < std::chrono::system_clock::duration::zero()) return std::chrono::milliseconds(0);  // mtime in the future
    auto wait = organizer_.config().settle - std::chrono::duration_cast<std::chrono::milliseconds>(age);
    return wait > std::chrono::milliseconds(0) ? wait : std::chrono::milliseconds(0);
}

void Watcher::handle_events() {
    alignas(inotify_event) char buf[16 * 1024];
    for (;;) {
        ssize_t n = read(inotify_fd_, buf, sizeof buf);
        if (n < 0) {
            if (errno == EAGAIN) return;
            if (errno == EINTR) continue;
            throw_errno("read(inotify)");
        }
        if (n == 0) return;
        for (char* p = buf; p < buf + n;) {
            auto* ev = reinterpret_cast<inotify_event*>(p);
            p += sizeof(inotify_event) + ev->len;

            if (ev->mask & IN_Q_OVERFLOW) {
                log::warn("inotify queue overflowed; some events were lost (run `orgit run-once` to catch up)");
                continue;
            }
            if (ev->mask & (IN_DELETE_SELF | IN_MOVE_SELF | IN_UNMOUNT))
                throw std::runtime_error("watched directory was removed, moved or unmounted");
            if (ev->mask & IN_IGNORED) throw std::runtime_error("inotify watch was removed");
            if ((ev->mask & IN_ISDIR) || ev->len == 0) continue;

            std::string name(ev->name);
            if (!organizer_.is_candidate_name(name)) {
                log::debug("ignoring {}", name);
                continue;
            }
            log::debug("event for {}", name);
            pending_[name] = Clock::now() + organizer_.config().settle;
        }
    }
}

void Watcher::flush_due(Clock::time_point now) {
    const auto& dir = organizer_.config().watch_dir;
    for (auto it = pending_.begin(); it != pending_.end();) {
        if (it->second > now) {
            ++it;
            continue;
        }
        const fs::path file = dir / it->first;
        // Still being modified (e.g. writer reopened the file)? Wait for it to go quiet.
        if (auto wait = remaining_settle(file); wait.count() > 0) {
            it->second = now + wait;
            ++it;
            continue;
        }
        organizer_.organize(file);
        it = pending_.erase(it);
    }
}

void Watcher::run() {
    const auto& dir = organizer_.config().watch_dir;
    constexpr uint32_t mask = IN_CLOSE_WRITE | IN_MOVED_TO | IN_ONLYDIR | IN_DELETE_SELF | IN_MOVE_SELF;
    watch_ = inotify_add_watch(inotify_fd_, dir.c_str(), mask);
    if (watch_ < 0) throw_errno("cannot watch " + dir.string());
    ready_ = true;
    log::info("watching {}{}", dir.string(), organizer_.config().dry_run ? " (dry-run)" : "");

    pollfd fds[2] = {{inotify_fd_, POLLIN, 0}, {stop_fd_, POLLIN, 0}};
    for (;;) {
        int timeout_ms = -1;
        if (!pending_.empty()) {
            auto next = std::min_element(pending_.begin(), pending_.end(),
                                         [](const auto& a, const auto& b) { return a.second < b.second; })->second;
            auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(next - Clock::now()).count();
            timeout_ms = static_cast<int>(std::max<long long>(0, ms) + 1);
        }
        int rc = poll(fds, 2, timeout_ms);
        if (rc < 0) {
            if (errno == EINTR) continue;
            throw_errno("poll");
        }
        if (fds[1].revents & POLLIN) {
            log::info("stopping");
            return;
        }
        if (fds[0].revents & POLLIN) handle_events();
        flush_due(Clock::now());
    }
}

}  // namespace orgit
