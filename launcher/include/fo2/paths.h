// Where things live and how the builder is invoked (docs/launcher.md, "Where things live"). Portable: std::filesystem
// and SDL's environment access only; paths are handled as UTF-8 strings.
#pragma once

#include <string>
#include <vector>

namespace fo2 {

struct Settings {
    std::string game;         // the player's FlatOut 2 folder
    std::string work;         // --work
    std::string out;          // --out
    std::string builder;      // fo2build.py
    std::string interpreter;  // python3 (Linux) / <kit>/tools/python/python.exe (Windows)
    int jobs = 0;             // 0: builder default
    std::string stop_file;    // --stop-file for this one run (never saved): see new_stop_file()
};

// Per-user folders: config (settings, launcher log), data (work, install). XDG on Linux, %APPDATA% and
// %LOCALAPPDATA% on Windows.
std::string config_dir();
std::string data_dir();

// fo2build.py next to the kit: looked for from `start` (default: the executable's folder) and up to four levels
// above it, as <dir>/tools/release/fo2build.py. Empty if not found.
std::string find_builder(const std::string &start = {});
// The kit root a builder path implies (<kit>/tools/release/fo2build.py), else empty.
std::string kit_of_builder(const std::string &builder);
// Platform default of the interpreter: `python3`, or the kit's python/python.exe on Windows (falls back to `python`).
std::string default_interpreter(const std::string &builder);

// Settings with defaults filled in for every empty field; `builder_hint` is a --builder argument.
Settings default_settings(const std::string &builder_hint = {});
void load_settings(Settings &settings);  // missing file or key keeps the value
bool save_settings(const Settings &settings);

// The stop interface (docs/launcher.md, "Cancellation"): a path that is unique to one builder invocation,
// `<work>/state/stop-<pid>-<time>`. The folder is created, the file does not exist yet; the builder watches for it and the
// launcher writes it on Cancel. Empty with `error` set if the folder cannot be made.
std::string new_stop_file(const std::string &work, std::string &error);

// argv for the child: interpreter, -I, builder, then the arguments. Never a shell string.
std::vector<std::string> builder_argv(const Settings &settings, const std::vector<std::string> &args);
std::vector<std::string> check_args(const Settings &settings);
std::vector<std::string> build_args(const Settings &settings);

// The installed game as the launcher starts it: `<out>/fo2.x86_64` (Linux) or `<out>/FlatOut2.exe` (Windows).
std::string game_exe_name();
std::string game_exe_path(const std::string &out);
// Starts it detached: working directory `<out>`, no arguments, the launcher's environment. `exe_name` replaces the
// platform's name (tests). False with a plain message in `error` if there is no such file or it cannot start.
bool launch_game(const std::string &out, std::string &error, const std::string &exe_name = {});

// A game folder looks plausible: a directory containing FlatOut2.exe (the builder's check is the real one).
bool game_folder_plausible(const std::string &game);
// Two paths overlap (equal, or one inside the other): the builder refuses these.
bool paths_overlap(const std::string &a, const std::string &b);

}  // namespace fo2
