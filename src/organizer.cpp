#include "organizer.hpp"

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <optional>
#include <system_error>
#include <vector>

#include "log.hpp"

namespace fs = std::filesystem;

namespace orgit {
namespace {

// Splits "archive.tar.gz" into {"archive", ".tar.gz"} and "a.b.txt" into {"a.b", ".txt"}.
std::pair<std::string, std::string> split_name(const std::string& name) {
    fs::path p(name);
    std::string ext = p.extension().string();
    std::string stem = p.stem().string();
    if (stem.size() > 4 && stem.compare(stem.size() - 4, 4, ".tar") == 0) {
        ext = ".tar" + ext;
        stem.resize(stem.size() - 4);
    }
    return {stem, ext};
}

std::string candidate_name(const std::string& stem, const std::string& ext, unsigned n) {
    if (n == 0) return stem + ext;
    return stem + " (" + std::to_string(n) + ")" + ext;
}

constexpr unsigned kMaxAttempts = 10000;

// Moves src into dir under `filename`, picking "name (N).ext" if taken.
// Atomic and race-free on filesystems supporting RENAME_NOREPLACE.
std::optional<fs::path> move_no_replace(const fs::path& src, const fs::path& dir, const std::string& filename,
                                        std::string& error) {
    auto [stem, ext] = split_name(filename);
    for (unsigned n = 0; n < kMaxAttempts; ++n) {
        fs::path dst = dir / candidate_name(stem, ext, n);
        if (renameat2(AT_FDCWD, src.c_str(), AT_FDCWD, dst.c_str(), RENAME_NOREPLACE) == 0) return dst;
        int e = errno;
        if (e == EEXIST) continue;
        if (e == EINVAL || e == ENOSYS) {
            // Filesystem lacks RENAME_NOREPLACE: best-effort check + plain rename.
            std::error_code ec;
            if (fs::symlink_status(dst, ec).type() != fs::file_type::not_found) continue;
            if (std::rename(src.c_str(), dst.c_str()) == 0) return dst;
            e = errno;
        }
        if (e == EXDEV) {
            std::error_code ec;
            if (fs::copy_file(src, dst, fs::copy_options::none, ec)) {
                if (fs::remove(src, ec)) return dst;
                error = "copied but could not remove source: " + ec.message();
                return std::nullopt;
            }
            if (ec == std::errc::file_exists) continue;
            error = "copy failed: " + ec.message();
            return std::nullopt;
        }
        error = std::strerror(e);
        return std::nullopt;
    }
    error = "could not find a free file name";
    return std::nullopt;
}

fs::path pick_free_path(const fs::path& dir, const std::string& filename) {
    auto [stem, ext] = split_name(filename);
    for (unsigned n = 0; n < kMaxAttempts; ++n) {
        fs::path dst = dir / candidate_name(stem, ext, n);
        std::error_code ec;
        if (fs::symlink_status(dst, ec).type() == fs::file_type::not_found) return dst;
    }
    return dir / filename;
}

}  // namespace

Organizer::Organizer(Config config) : config_(std::move(config)) {
    config_.validate();
    ext_to_category_ = config_.extension_map();
    ignored_.insert(config_.ignore_extensions.begin(), config_.ignore_extensions.end());
}

std::string Organizer::category_for(const fs::path& file) const {
    auto it = ext_to_category_.find(normalize_extension(file.extension().string()));
    return it != ext_to_category_.end() ? it->second : config_.fallback_category;
}

bool Organizer::is_candidate_name(const std::string& filename) const {
    if (filename.empty() || filename.front() == '.') return false;  // hidden / ".foo.part" style temps
    if (filename.back() == '~') return false;                       // editor backups
    return !ignored_.contains(normalize_extension(fs::path(filename).extension().string()));
}

Organizer::Result Organizer::organize(const fs::path& file) const {
    Result r;
    r.from = file;
    auto skip = [&](std::string why) {
        r.outcome = Outcome::Skipped;
        r.detail = std::move(why);
        log::debug("skip {}: {}", file.string(), r.detail);
        return r;
    };

    try {
        std::error_code ec;
        auto st = fs::symlink_status(file, ec);
        if (ec || st.type() == fs::file_type::not_found) return skip("no longer exists");
        if (st.type() != fs::file_type::regular) return skip("not a regular file");
        const std::string name = file.filename().string();
        if (!is_candidate_name(name)) return skip("hidden or temporary file");

        const fs::path dest_dir = file.parent_path() / category_for(file);

        if (config_.dry_run) {
            r.outcome = Outcome::WouldMove;
            r.to = pick_free_path(dest_dir, name);
            log::info("[dry-run] would move {} -> {}", file.string(), r.to.string());
            return r;
        }

        fs::create_directories(dest_dir, ec);
        if (ec) {
            r.outcome = Outcome::Failed;
            r.detail = "cannot create " + dest_dir.string() + ": " + ec.message();
            log::error("{}", r.detail);
            return r;
        }
        std::string err;
        if (auto dst = move_no_replace(file, dest_dir, name, err)) {
            r.outcome = Outcome::Moved;
            r.to = *dst;
            log::info("moved {} -> {}", file.string(), dst->string());
        } else {
            r.outcome = Outcome::Failed;
            r.detail = err;
            log::error("failed to move {}: {}", file.string(), err);
        }
    } catch (const std::exception& e) {
        r.outcome = Outcome::Failed;
        r.detail = e.what();
        log::error("failed to organize {}: {}", file.string(), e.what());
    }
    return r;
}

Organizer::Summary Organizer::organize_all() const {
    Summary s;
    std::vector<fs::path> files;
    std::error_code ec;
    for (fs::directory_iterator it(config_.watch_dir, ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code e2;
        if (it->symlink_status(e2).type() == fs::file_type::regular) files.push_back(it->path());
    }
    if (ec) {
        log::error("cannot read {}: {}", config_.watch_dir.string(), ec.message());
        ++s.failed;
        return s;
    }
    std::sort(files.begin(), files.end());
    for (const auto& f : files) {
        switch (organize(f).outcome) {
            case Outcome::Moved:
            case Outcome::WouldMove: ++s.moved; break;
            case Outcome::Skipped: ++s.skipped; break;
            case Outcome::Failed: ++s.failed; break;
        }
    }
    return s;
}

}  // namespace orgit
