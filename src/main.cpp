#include <csignal>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <optional>
#include <string>

#include "config.hpp"
#include "log.hpp"
#include "organizer.hpp"
#include "watcher.hpp"

#ifndef ORGIT_VERSION
#define ORGIT_VERSION "dev"
#endif

namespace fs = std::filesystem;
using namespace orgit;

namespace {

Watcher* g_watcher = nullptr;
void on_signal(int) {
    if (g_watcher) g_watcher->request_stop();
}

constexpr const char* kUsage = R"(orgit - organize ~/Downloads into category folders

Usage: orgit [command] [options]

Commands:
  daemon        Watch the directory and organize new files (default)
  run-once      Organize files already in the directory, then exit
  show-config   Print the effective configuration and exit
  help          Show this help
  version       Show version

Options:
  -c, --config PATH   Config file (default: ~/.config/orgit/config.toml)
  -d, --dir PATH      Directory to organize (overrides config)
  -n, --dry-run       Only log what would be moved
  -v, --verbose       Debug logging
  -h, --help          Show this help
  -V, --version       Show version
)";

struct Args {
    std::string command = "daemon";
    std::optional<fs::path> config;
    std::optional<fs::path> dir;
    bool dry_run = false;
    bool verbose = false;
};

int usage_error(const std::string& msg) {
    std::fprintf(stderr, "orgit: %s\n\n%s", msg.c_str(), kUsage);
    return 2;
}

}  // namespace

int main(int argc, char** argv) {
    Args a;
    bool have_command = false;
    for (int i = 1; i < argc; ++i) {
        std::string s = argv[i];
        auto value = [&](std::string& out) {
            if (i + 1 >= argc) return false;
            out = argv[++i];
            return true;
        };
        std::string v;
        if (s == "-h" || s == "--help" || s == "help") { std::fputs(kUsage, stdout); return 0; }
        if (s == "-V" || s == "--version" || s == "version") { std::puts("orgit " ORGIT_VERSION); return 0; }
        if (s == "-n" || s == "--dry-run") a.dry_run = true;
        else if (s == "-v" || s == "--verbose") a.verbose = true;
        else if (s == "-c" || s == "--config") { if (!value(v)) return usage_error(s + " needs a value"); a.config = v; }
        else if (s == "-d" || s == "--dir") { if (!value(v)) return usage_error(s + " needs a value"); a.dir = v; }
        else if (!s.empty() && s[0] != '-' && !have_command) { a.command = s; have_command = true; }
        else return usage_error("unknown argument '" + s + "'");
    }
    if (a.command != "daemon" && a.command != "run-once" && a.command != "show-config")
        return usage_error("unknown command '" + a.command + "'");

    if (a.verbose) log::set_level(log::Level::Debug);

    try {
        Config cfg;
        if (a.config) {
            if (!fs::exists(*a.config)) throw ConfigError("config file not found: " + a.config->string());
            cfg = Config::load(*a.config);
        } else if (auto p = Config::default_path(); fs::exists(p)) {
            cfg = Config::load(p);
            log::debug("loaded {}", p.string());
        } else {
            cfg = Config::defaults();
            log::debug("no config file at {}, using defaults", p.string());
        }
        if (a.dir) cfg.watch_dir = expand_home(a.dir->string());
        if (a.dry_run) cfg.dry_run = true;
        cfg.validate();

        if (a.command == "show-config") {
            std::fputs(cfg.to_toml().c_str(), stdout);
            return 0;
        }

        std::error_code ec;
        if (!fs::is_directory(cfg.watch_dir, ec)) {
            log::error("{} is not a directory", cfg.watch_dir.string());
            return 1;
        }

        Organizer organizer(cfg);

        if (a.command == "run-once") {
            auto s = organizer.organize_all();
            log::info("done: {} {}, {} skipped, {} failed", s.moved, cfg.dry_run ? "would be moved" : "moved",
                      s.skipped, s.failed);
            return s.failed ? 1 : 0;
        }

        Watcher watcher(organizer);
        g_watcher = &watcher;
        struct sigaction sa{};
        sa.sa_handler = on_signal;
        sigemptyset(&sa.sa_mask);
        sigaction(SIGINT, &sa, nullptr);
        sigaction(SIGTERM, &sa, nullptr);
        watcher.run();
        g_watcher = nullptr;
        return 0;
    } catch (const std::exception& e) {
        log::error("{}", e.what());
        return 1;
    }
}
