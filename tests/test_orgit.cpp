#include <chrono>
#include <cstdio>
#include <fstream>
#include <functional>
#include <thread>
#include <unistd.h>

#include "config.hpp"
#include "log.hpp"
#include "organizer.hpp"
#include "watcher.hpp"

namespace fs = std::filesystem;
using namespace orgit;
using namespace std::chrono_literals;

static int g_failures = 0;
#define CHECK(cond)                                                                   \
    do {                                                                              \
        if (!(cond)) {                                                                \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);      \
            ++g_failures;                                                             \
        }                                                                             \
    } while (0)

struct TempDir {
    fs::path path;
    TempDir() {
        path = fs::temp_directory_path() / ("orgit-test-" + std::to_string(::getpid()) + "-" +
                                            std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
        fs::create_directories(path);
    }
    ~TempDir() { std::error_code ec; fs::remove_all(path, ec); }
};

static void touch(const fs::path& p, const std::string& content = "x") {
    std::ofstream(p) << content;
}

static std::string slurp(const fs::path& p) {
    std::ifstream f(p);
    return {std::istreambuf_iterator<char>(f), {}};
}

static Config cfg_for(const fs::path& dir) {
    Config c = Config::defaults();
    c.watch_dir = dir;
    c.settle = 100ms;
    c.validate();
    return c;
}

static bool wait_for(const std::function<bool()>& pred, std::chrono::milliseconds timeout = 5s) {
    auto end = std::chrono::steady_clock::now() + timeout;
    while (std::chrono::steady_clock::now() < end) {
        if (pred()) return true;
        std::this_thread::sleep_for(20ms);
    }
    return pred();
}

static void test_categories() {
    TempDir t;
    Organizer o(cfg_for(t.path));
    CHECK(o.category_for("report.pdf") == "Documents");
    CHECK(o.category_for("WALLPAPER.PNG") == "Images");
    CHECK(o.category_for("song.mp3") == "Audio");
    CHECK(o.category_for("clip.mkv") == "Videos");
    CHECK(o.category_for("a.tar.gz") == "Archives");
    CHECK(o.category_for("App.AppImage") == "Installers");
    CHECK(o.category_for("installer.deb") == "Installers");
    CHECK(o.category_for("setup.exe") == "Executables");
    CHECK(o.category_for("mystery.xyz") == "Other");
    CHECK(o.category_for("noextension") == "Other");
}

static void test_candidates() {
    TempDir t;
    Organizer o(cfg_for(t.path));
    CHECK(o.is_candidate_name("file.pdf"));
    CHECK(!o.is_candidate_name("file.pdf.part"));
    CHECK(!o.is_candidate_name("file.CRDOWNLOAD"));
    CHECK(!o.is_candidate_name(".hidden"));
    CHECK(!o.is_candidate_name(".com.google.Chrome.abc123"));
    CHECK(!o.is_candidate_name("backup~"));
}

static void test_run_once() {
    TempDir t;
    for (auto n : {"report.pdf", "notes.txt", "wallpaper.png", "song.mp3", "installer.deb", "project.zip", "x.unknown"})
        touch(t.path / n);
    touch(t.path / "video.mp4.part");
    touch(t.path / ".hidden.pdf");
    fs::create_directory(t.path / "some-dir");
    touch(t.path / "some-dir" / "inner.pdf");

    Organizer o(cfg_for(t.path));
    auto s = o.organize_all();
    CHECK(s.moved == 7);
    CHECK(s.failed == 0);
    CHECK(fs::exists(t.path / "Documents/report.pdf"));
    CHECK(fs::exists(t.path / "Documents/notes.txt"));
    CHECK(fs::exists(t.path / "Images/wallpaper.png"));
    CHECK(fs::exists(t.path / "Audio/song.mp3"));
    CHECK(fs::exists(t.path / "Installers/installer.deb"));
    CHECK(fs::exists(t.path / "Archives/project.zip"));
    CHECK(fs::exists(t.path / "Other/x.unknown"));
    CHECK(!fs::exists(t.path / "report.pdf"));
    // untouched
    CHECK(fs::exists(t.path / "video.mp4.part"));
    CHECK(fs::exists(t.path / ".hidden.pdf"));
    CHECK(fs::exists(t.path / "some-dir/inner.pdf"));
}

static void test_collisions() {
    TempDir t;
    Organizer o(cfg_for(t.path));
    touch(t.path / "a.pdf", "first");
    CHECK(o.organize(t.path / "a.pdf").outcome == Organizer::Outcome::Moved);
    touch(t.path / "a.pdf", "second");
    auto r = o.organize(t.path / "a.pdf");
    CHECK(r.outcome == Organizer::Outcome::Moved);
    touch(t.path / "a.pdf", "third");
    o.organize(t.path / "a.pdf");
    CHECK(slurp(t.path / "Documents/a.pdf") == "first");
    CHECK(slurp(t.path / "Documents/a (1).pdf") == "second");
    CHECK(slurp(t.path / "Documents/a (2).pdf") == "third");

    touch(t.path / "b.tar.gz", "1");
    o.organize(t.path / "b.tar.gz");
    touch(t.path / "b.tar.gz", "2");
    o.organize(t.path / "b.tar.gz");
    CHECK(fs::exists(t.path / "Archives/b (1).tar.gz"));
}

static void test_dry_run() {
    TempDir t;
    touch(t.path / "a.pdf");
    Config c = cfg_for(t.path);
    c.dry_run = true;
    Organizer o(c);
    auto s = o.organize_all();
    CHECK(s.moved == 1);
    CHECK(fs::exists(t.path / "a.pdf"));
    CHECK(!fs::exists(t.path / "Documents"));
}

static void test_symlink_skipped() {
    TempDir t;
    touch(t.path / "real.pdf");
    fs::create_symlink(t.path / "real.pdf", t.path / "link.pdf");
    Organizer o(cfg_for(t.path));
    CHECK(o.organize(t.path / "link.pdf").outcome == Organizer::Outcome::Skipped);
    CHECK(fs::is_symlink(t.path / "link.pdf"));
}

static void test_config() {
    TempDir t;
    auto p = t.path / "c.toml";
    touch(p, R"(
watch_dir = "/tmp/xyz"
dry_run = true
settle_ms = 10
[categories]
Books = ["EPUB", ".mobi"]
Documents = ["pdf"]
Images = []
)");
    Config c = Config::load(p);
    CHECK(c.watch_dir == "/tmp/xyz");
    CHECK(c.dry_run);
    CHECK(c.settle == 10ms);
    Organizer o(c);
    CHECK(o.category_for("x.epub") == "Books");
    CHECK(o.category_for("x.mobi") == "Books");
    CHECK(o.category_for("x.pdf") == "Documents");
    CHECK(o.category_for("x.txt") == "Other");  // Documents was replaced
    CHECK(o.category_for("x.png") == "Other");  // Images removed

    touch(p, "[categories]\nA = [\"zip\"]\nArchives = [\"zip\"]\n");
    bool threw = false;
    try { Config::load(p); } catch (const ConfigError&) { threw = true; }
    CHECK(threw);  // zip in two categories

    touch(p, "watch_dir = [1]\n");
    threw = false;
    try { Config::load(p); } catch (const ConfigError&) { threw = true; }
    CHECK(threw);

    touch(p, "this is not toml");
    threw = false;
    try { Config::load(p); } catch (const ConfigError&) { threw = true; }
    CHECK(threw);

    touch(p, "[categories]\n\"../evil\" = [\"zip\"]\n");
    threw = false;
    try { Config::load(p); } catch (const ConfigError&) { threw = true; }
    CHECK(threw);
}

static void test_watcher() {
    TempDir t;
    Organizer o(cfg_for(t.path));
    touch(t.path / "preexisting.pdf");  // must NOT be organized by the daemon

    Watcher w(o);
    std::thread th([&] { try { w.run(); } catch (const std::exception& e) { std::fprintf(stderr, "watcher: %s\n", e.what()); ++g_failures; } });
    CHECK(wait_for([&] { return w.ready(); }));

    // Plain write.
    touch(t.path / "new.png");
    CHECK(wait_for([&] { return fs::exists(t.path / "Images/new.png"); }));

    // Browser style: write *.crdownload, then rename into place.
    touch(t.path / "movie.mp4.crdownload");
    std::this_thread::sleep_for(300ms);
    CHECK(fs::exists(t.path / "movie.mp4.crdownload"));
    fs::rename(t.path / "movie.mp4.crdownload", t.path / "movie.mp4");
    CHECK(wait_for([&] { return fs::exists(t.path / "Videos/movie.mp4"); }));
    CHECK(!fs::exists(t.path / "Videos/movie.mp4.crdownload"));

    // A file still being written is held back until it goes quiet.
    {
        std::ofstream f(t.path / "slow.zip");
        for (int i = 0; i < 6; ++i) {
            f << "chunk";
            f.flush();
            std::this_thread::sleep_for(50ms);
        }
    }
    CHECK(wait_for([&] { return fs::exists(t.path / "Archives/slow.zip"); }));

    // Directories are left alone.
    fs::create_directory(t.path / "newdir");
    std::this_thread::sleep_for(400ms);
    CHECK(fs::is_directory(t.path / "newdir"));

    CHECK(fs::exists(t.path / "preexisting.pdf"));

    w.request_stop();
    th.join();
}

int main() {
    log::set_level(log::Level::Warn);
    test_categories();
    test_candidates();
    test_run_once();
    test_collisions();
    test_dry_run();
    test_symlink_skipped();
    test_config();
    test_watcher();
    if (g_failures) {
        std::fprintf(stderr, "%d check(s) failed\n", g_failures);
        return 1;
    }
    std::puts("all tests passed");
    return 0;
}
