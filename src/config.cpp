#include "config.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <pwd.h>
#include <sstream>
#include <unistd.h>

#include "log.hpp"

// toml++ is vendored; include it as a system header so its warnings stay quiet.
#include <toml++/toml.hpp>

namespace fs = std::filesystem;

namespace orgit {

fs::path home_dir() {
    if (const char* h = std::getenv("HOME"); h && *h) return h;
    if (const passwd* pw = getpwuid(getuid()); pw && pw->pw_dir) return pw->pw_dir;
    throw ConfigError("cannot determine home directory");
}

fs::path expand_home(const std::string& p) {
    if (p == "~") return home_dir();
    if (p.size() > 1 && p[0] == '~' && p[1] == '/') return home_dir() / p.substr(2);
    return p;
}

std::string normalize_extension(std::string ext) {
    if (!ext.empty() && ext.front() == '.') ext.erase(0, 1);
    std::transform(ext.begin(), ext.end(), ext.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return ext;
}

Config Config::defaults() {
    Config c;
    c.watch_dir = home_dir() / "Downloads";
    c.ignore_extensions = {"part", "crdownload", "tmp", "temp", "download", "opdownload", "partial"};
    c.categories = {
        {"Documents", {"pdf", "doc", "docx", "odt", "rtf", "txt", "md", "csv", "xls", "xlsx", "ods", "ppt", "pptx", "odp"}},
        {"Images", {"png", "jpg", "jpeg", "gif", "webp", "svg", "bmp", "tiff"}},
        {"Audio", {"mp3", "wav", "flac", "ogg", "m4a", "aac"}},
        {"Videos", {"mp4", "mkv", "mov", "webm", "avi"}},
        {"Archives", {"zip", "tar", "gz", "bz2", "xz", "zst", "7z", "rar", "tgz"}},
        {"Installers", {"deb", "rpm", "appimage"}},
        {"Executables", {"exe", "msi"}},
    };
    return c;
}

fs::path Config::default_path() {
    if (const char* x = std::getenv("XDG_CONFIG_HOME"); x && *x) return fs::path(x) / "orgit" / "config.toml";
    return home_dir() / ".config" / "orgit" / "config.toml";
}

namespace {

std::vector<std::string> read_string_array(const toml::node& node, const std::string& key) {
    const auto* arr = node.as_array();
    if (!arr) throw ConfigError("config: '" + key + "' must be an array of strings");
    std::vector<std::string> out;
    for (const auto& el : *arr) {
        auto s = el.value<std::string>();
        if (!s) throw ConfigError("config: '" + key + "' must contain only strings");
        out.push_back(*s);
    }
    return out;
}

}  // namespace

Config Config::load(const fs::path& path) {
    Config c = defaults();

    toml::table tbl;
    try {
        tbl = toml::parse_file(path.string());
    } catch (const toml::parse_error& e) {
        std::ostringstream os;
        os << "cannot parse " << path.string() << ": " << e.description() << " (line "
           << e.source().begin.line << ", column " << e.source().begin.column << ")";
        throw ConfigError(os.str());
    }

    for (const auto& [key, node] : tbl) {
        const std::string k(key.str());
        if (k == "watch_dir") {
            auto v = node.value<std::string>();
            if (!v) throw ConfigError("config: 'watch_dir' must be a string");
            c.watch_dir = expand_home(*v);
        } else if (k == "dry_run") {
            auto v = node.value<bool>();
            if (!v) throw ConfigError("config: 'dry_run' must be a boolean");
            c.dry_run = *v;
        } else if (k == "settle_ms") {
            auto v = node.value<int64_t>();
            if (!v || *v < 0) throw ConfigError("config: 'settle_ms' must be a non-negative integer");
            c.settle = std::chrono::milliseconds(*v);
        } else if (k == "fallback_category") {
            auto v = node.value<std::string>();
            if (!v) throw ConfigError("config: 'fallback_category' must be a string");
            c.fallback_category = *v;
        } else if (k == "ignore_extensions") {
            c.ignore_extensions = read_string_array(node, k);
        } else if (k == "categories") {
            const auto* t = node.as_table();
            if (!t) throw ConfigError("config: 'categories' must be a table");
            for (const auto& [name, exts] : *t) {
                // A user-defined category replaces the built-in one of the same name.
                // An empty array removes a built-in category.
                auto list = read_string_array(exts, "categories." + std::string(name.str()));
                if (list.empty())
                    c.categories.erase(std::string(name.str()));
                else
                    c.categories[std::string(name.str())] = std::move(list);
            }
        } else {
            log::warn("config: ignoring unknown key '{}'", k);
        }
    }

    c.validate();
    return c;
}

void Config::validate() {
    auto check_name = [](const std::string& n, const char* what) {
        if (n.empty() || n == "." || n == ".." || n.find('/') != std::string::npos || n.find('\0') != std::string::npos)
            throw ConfigError(std::string("config: invalid ") + what + " name '" + n + "'");
    };
    check_name(fallback_category, "fallback category");
    for (auto& [name, exts] : categories) {
        check_name(name, "category");
        for (auto& e : exts) {
            e = normalize_extension(e);
            if (e.empty() || e.find('.') != std::string::npos || e.find('/') != std::string::npos)
                throw ConfigError("config: invalid extension in category '" + name + "' (use e.g. \"pdf\", not \".tar.gz\")");
        }
    }
    for (auto& e : ignore_extensions) {
        e = normalize_extension(e);
        if (e.empty()) throw ConfigError("config: empty entry in ignore_extensions");
    }
    if (watch_dir.empty()) throw ConfigError("config: watch_dir is empty");
    watch_dir = watch_dir.lexically_normal();
    if (!watch_dir.empty() && watch_dir.filename().empty()) watch_dir = watch_dir.parent_path();  // strip trailing '/'
    (void)extension_map();  // detects conflicts
}

std::unordered_map<std::string, std::string> Config::extension_map() const {
    std::unordered_map<std::string, std::string> map;
    for (const auto& [name, exts] : categories) {
        for (const auto& e : exts) {
            auto [it, inserted] = map.emplace(normalize_extension(e), name);
            if (!inserted && it->second != name)
                throw ConfigError("config: extension '" + e + "' is in both '" + it->second + "' and '" + name + "'");
        }
    }
    return map;
}

std::string Config::to_toml() const {
    auto quote_list = [](const std::vector<std::string>& v) {
        std::string s = "[";
        for (size_t i = 0; i < v.size(); ++i) s += (i ? ", \"" : "\"") + v[i] + "\"";
        return s + "]";
    };
    std::ostringstream os;
    os << "watch_dir = \"" << watch_dir.string() << "\"\n"
       << "dry_run = " << (dry_run ? "true" : "false") << "\n"
       << "settle_ms = " << settle.count() << "\n"
       << "fallback_category = \"" << fallback_category << "\"\n"
       << "ignore_extensions = " << quote_list(ignore_extensions) << "\n\n[categories]\n";
    for (const auto& [name, exts] : categories) os << "\"" << name << "\" = " << quote_list(exts) << "\n";
    return os.str();
}

}  // namespace orgit
