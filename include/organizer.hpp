#pragma once

#include <cstddef>
#include <filesystem>
#include <string>
#include <unordered_map>
#include <unordered_set>

#include "config.hpp"

namespace orgit {

class Organizer {
public:
    enum class Outcome { Moved, WouldMove, Skipped, Failed };

    struct Result {
        Outcome outcome = Outcome::Skipped;
        std::filesystem::path from;
        std::filesystem::path to;  // set for Moved / WouldMove
        std::string detail;        // reason for Skipped / Failed
    };

    struct Summary {
        std::size_t moved = 0;  // includes would-move in dry-run mode
        std::size_t skipped = 0;
        std::size_t failed = 0;
    };

    explicit Organizer(Config config);

    const Config& config() const { return config_; }

    // Category folder name for a file name (never empty).
    std::string category_for(const std::filesystem::path& file) const;

    // Cheap, name-only filter: false for hidden files and temporary
    // (in-progress download) extensions. Used by the watcher to avoid queuing noise.
    bool is_candidate_name(const std::string& filename) const;

    // Organize a single file inside watch_dir. Never overwrites, never throws.
    Result organize(const std::filesystem::path& file) const;

    // Organize every top-level regular file in watch_dir (the `run-once` command).
    Summary organize_all() const;

private:
    Config config_;
    std::unordered_map<std::string, std::string> ext_to_category_;
    std::unordered_set<std::string> ignored_;
};

}  // namespace orgit
