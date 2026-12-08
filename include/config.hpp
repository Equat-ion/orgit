#pragma once

#include <chrono>
#include <filesystem>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <vector>

namespace orgit {

class ConfigError : public std::runtime_error {
    using std::runtime_error::runtime_error;
};

struct Config {
    // Directory to watch / organize. "~" is expanded on load.
    std::filesystem::path watch_dir;
    // Log what would happen without touching any file.
    bool dry_run = false;
    // A file must be quiet (no writes) for this long before it is moved.
    std::chrono::milliseconds settle{1500};
    // Category used when no extension matches.
    std::string fallback_category = "Other";
    // Lower-case extensions (no dot) that are never moved (in-progress downloads).
    std::vector<std::string> ignore_extensions;
    // category name -> lower-case extensions (no dot).
    std::map<std::string, std::vector<std::string>> categories;

    // Built-in defaults (watch_dir = ~/Downloads).
    static Config defaults();
    // Defaults overlaid with the TOML file at `path`. Throws ConfigError.
    static Config load(const std::filesystem::path& path);
    // $XDG_CONFIG_HOME/orgit/config.toml or ~/.config/orgit/config.toml
    static std::filesystem::path default_path();

    // Checks invariants and normalises values. Throws ConfigError.
    void validate();
    // extension -> category. Throws ConfigError if an extension is ambiguous.
    std::unordered_map<std::string, std::string> extension_map() const;
    // Human readable dump (TOML) of the effective configuration.
    std::string to_toml() const;
};

std::filesystem::path home_dir();
std::filesystem::path expand_home(const std::string& p);
std::string normalize_extension(std::string ext);

}  // namespace orgit
