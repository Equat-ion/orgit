# orgit

A tiny Linux daemon (C++20, CMake, `systemd --user`) that watches `~/Downloads`
and moves finished downloads into category folders.

```
~/Downloads/report.pdf   ->  ~/Downloads/Documents/report.pdf
~/Downloads/song.mp3     ->  ~/Downloads/Audio/song.mp3
```

## Behaviour

- **Fully automatic**: new files are moved as soon as they are complete.
- **Existing files are left alone** by the daemon. Run `orgit run-once` when you want to tidy them (add `-n` to preview).
- Detection uses **inotify** (`IN_CLOSE_WRITE` + `IN_MOVED_TO`), so finished writes and browser "rename `.part`/`.crdownload` into place" are both caught. A file must also be quiet for `settle_ms` (default 1.5 s).
- Never overwrites: collisions become `name (1).ext`, `name (2).ext`, … (`RENAME_NOREPLACE`, so it is race-free).
- Only top-level **regular files** are moved. Directories, symlinks, hidden files and temp files (`.part`, `.crdownload`, `.tmp`, …) are ignored.
- Unknown extensions go to `Other/`. Matching is case-insensitive on the last extension (`a.tar.gz` -> `Archives`).

## Build, test, install

```sh
cmake -S . -B build
cmake --build build
ctest --test-dir build
cmake --install build --prefix ~/.local     # binary, systemd unit, example config
```

Requires GCC 11+/Clang 14+, CMake 3.20+, Linux. [toml++](https://github.com/marzer/tomlplusplus) is used if installed on the system, otherwise fetched automatically via CMake `FetchContent`.

## Run as a user service

```sh
systemctl --user daemon-reload
systemctl --user enable --now orgit
journalctl --user -u orgit -f
```

Want to try it first? Set `dry_run = true` in the config (or run `orgit daemon --dry-run`) and watch the journal.

## CLI

```
orgit [daemon|run-once|show-config] [-c config.toml] [-d dir] [-n|--dry-run] [-v]
```

## Configuration

Optional: `~/.config/orgit/config.toml` (see [config/config.example.toml](config/config.example.toml)).

```sh
mkdir -p ~/.config/orgit && cp ~/.local/share/orgit/config.example.toml ~/.config/orgit/config.toml
systemctl --user restart orgit
```

A category you define replaces the built-in one of the same name; an empty array removes it.
`orgit show-config` prints the effective settings.

## Layout

| Path | Purpose |
| --- | --- |
| `src/main.cpp` | CLI, signal handling |
| `src/watcher.cpp` | inotify loop, settle debounce |
| `src/organizer.cpp` | categorisation and safe moves |
| `src/config.cpp` | TOML config loading/validation |
| `src/log.cpp` | stderr / journald logging |
| `systemd/orgit.service.in` | user unit template |
| `tests/test_orgit.cpp` | unit + inotify integration tests |

## Known limits

- Not recursive (by design for v1).
- If the inotify queue overflows (thousands of simultaneous files) a warning is logged; run `orgit run-once` to catch up.
