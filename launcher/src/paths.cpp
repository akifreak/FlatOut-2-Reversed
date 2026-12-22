#include "fo2/paths.h"

#include <SDL3/SDL_filesystem.h>
#include <SDL3/SDL_stdinc.h>

#include <SDL3/SDL_process.h>
#include <SDL3/SDL_properties.h>
#include <SDL3/SDL_error.h>

#include <chrono>
#include <filesystem>
#include <fstream>

#ifdef _WIN32
#include <process.h>
#else
#include <unistd.h>
#endif

namespace fs = std::filesystem;

namespace fo2 {
namespace {

fs::path from_utf8(const std::string &text) {
    return fs::u8path(text);
}

std::string to_utf8(const fs::path &path) {
    auto text = path.generic_u8string();  // C++17: std::string; C++20: u8string (not used here)
    return std::string(text.begin(), text.end());
}

std::string env(const char *name) {
    const char *value = SDL_getenv(name);
    return value ? value : "";
}

std::string home() {
    std::string h = env("HOME");
    return h.empty() ? env("USERPROFILE") : h;
}

}  // namespace

std::string config_dir() {
#ifdef _WIN32
    std::string base = env("APPDATA");
    if (base.empty()) base = home();
    return to_utf8(from_utf8(base) / "fo2recomp");
#else
    std::string base = env("XDG_CONFIG_HOME");
    if (base.empty()) base = home() + "/.config";
    return to_utf8(from_utf8(base) / "fo2recomp");
#endif
}

std::string data_dir() {
#ifdef _WIN32
    std::string base = env("LOCALAPPDATA");
    if (base.empty()) base = home();
    return to_utf8(from_utf8(base) / "fo2recomp");
#else
    std::string base = env("XDG_DATA_HOME");
    if (base.empty()) base = home() + "/.local/share";
    return to_utf8(from_utf8(base) / "fo2recomp");
#endif
}

std::string find_builder(const std::string &start) {
    fs::path dir;
    if (!start.empty()) {
        dir = from_utf8(start);
    } else if (const char *base = SDL_GetBasePath()) {
        dir = from_utf8(base);
    }
    std::error_code ec;
    for (int level = 0; level < 5 && !dir.empty(); ++level) {
        fs::path candidate = dir / "tools" / "release" / "fo2build.py";
        if (fs::is_regular_file(candidate, ec)) return to_utf8(candidate);
        fs::path parent = dir.parent_path();
        if (parent == dir) break;
        dir = parent;
    }
    return {};
}

std::string kit_of_builder(const std::string &builder) {
    if (builder.empty()) return {};
    fs::path p = from_utf8(builder).lexically_normal();
    if (p.filename() != "fo2build.py") return {};
    fs::path release = p.parent_path();
    if (release.filename() != "release" || release.parent_path().filename() != "tools") return {};
    return to_utf8(release.parent_path().parent_path());
}

std::string default_interpreter(const std::string &builder) {
#ifdef _WIN32
    std::string kit = kit_of_builder(builder);
    std::error_code ec;
    if (!kit.empty()) {
        for (const char *rel : {"tools/python/python.exe", "python/python.exe"}) {
            fs::path candidate = from_utf8(kit) / rel;
            if (fs::is_regular_file(candidate, ec)) return to_utf8(candidate);
        }
    }
    return "python";
#else
    (void)builder;
    return "python3";
#endif
}

Settings default_settings(const std::string &builder_hint) {
    Settings s;
    s.builder = builder_hint.empty() ? find_builder() : builder_hint;
    s.interpreter = default_interpreter(s.builder);
    fs::path data = from_utf8(data_dir());
    s.work = to_utf8(data / "work");
    s.out = to_utf8(data / "install");
    return s;
}

static std::string settings_file() {
    return to_utf8(from_utf8(config_dir()) / "settings.txt");
}

void load_settings(Settings &settings) {
    std::ifstream in(from_utf8(settings_file()), std::ios::binary);
    std::string line;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        std::string key = line.substr(0, eq), value = line.substr(eq + 1);
        if (value.empty()) continue;
        if (key == "game") settings.game = value;
        else if (key == "work") settings.work = value;
        else if (key == "out") settings.out = value;
        else if (key == "builder") settings.builder = value;
        else if (key == "interpreter") settings.interpreter = value;
        else if (key == "jobs") settings.jobs = SDL_atoi(value.c_str());
    }
}

bool save_settings(const Settings &settings) {
    std::error_code ec;
    fs::create_directories(from_utf8(config_dir()), ec);
    std::ofstream out(from_utf8(settings_file()), std::ios::binary | std::ios::trunc);
    if (!out) return false;
    out << "game=" << settings.game << "\nwork=" << settings.work << "\nout=" << settings.out
        << "\nbuilder=" << settings.builder << "\ninterpreter=" << settings.interpreter
        << "\njobs=" << settings.jobs << "\n";
    return bool(out);
}

std::vector<std::string> builder_argv(const Settings &settings, const std::vector<std::string> &args) {
    std::vector<std::string> argv{settings.interpreter, "-I", settings.builder};
    argv.insert(argv.end(), args.begin(), args.end());
    return argv;
}

std::vector<std::string> check_args(const Settings &settings) {
    return {"--game", settings.game, "--check-game"};
}

std::vector<std::string> build_args(const Settings &settings) {
    std::vector<std::string> args{"--game", settings.game, "--out", settings.out, "--work", settings.work};
    if (settings.jobs > 0) {
        args.push_back("--jobs");
        args.push_back(std::to_string(settings.jobs));
    }
    if (!settings.stop_file.empty()) {
        args.push_back("--stop-file");
        args.push_back(settings.stop_file);
    }
    return args;
}

std::string new_stop_file(const std::string &work, std::string &error) {
    std::error_code ec;
    fs::path dir = from_utf8(work) / "state";
    fs::create_directories(dir, ec);
    if (ec || !fs::is_directory(dir, ec)) {
        error = "Cannot create the folder " + to_utf8(dir) + " for the stop file.";
        return {};
    }
#ifdef _WIN32
    const long pid = (long)_getpid();
#else
    const long pid = (long)getpid();
#endif
    const long long now = std::chrono::duration_cast<std::chrono::milliseconds>(
                              std::chrono::system_clock::now().time_since_epoch()).count();
    for (int attempt = 0; attempt < 100; ++attempt) {
        std::string name = "stop-" + std::to_string(pid) + "-" + std::to_string(now + attempt);
        fs::path path = dir / name;
        if (!fs::exists(fs::symlink_status(path, ec))) return to_utf8(path);
    }
    error = "Cannot find a free name for the stop file in " + to_utf8(dir) + ".";
    return {};
}

std::string game_exe_name() {
#ifdef _WIN32
    return "FlatOut2.exe";
#else
    return "fo2.x86_64";
#endif
}

std::string game_exe_path(const std::string &out) {
    return to_utf8(from_utf8(out) / game_exe_name());
}

bool launch_game(const std::string &out, std::string &error, const std::string &exe_name) {
    std::error_code ec;
    fs::path exe = from_utf8(out) / (exe_name.empty() ? game_exe_name() : exe_name);
    if (out.empty() || !fs::is_regular_file(exe, ec)) {
        error = "The game is not installed yet: " + to_utf8(exe) + " does not exist.";
        return false;
    }
    std::string path = to_utf8(exe), dir = out;
    const char *args[] = {path.c_str(), nullptr};  // no arguments
    SDL_PropertiesID props = SDL_CreateProperties();
    SDL_SetPointerProperty(props, SDL_PROP_PROCESS_CREATE_ARGS_POINTER, (void *)args);
    SDL_SetStringProperty(props, SDL_PROP_PROCESS_CREATE_WORKING_DIRECTORY_STRING, dir.c_str());
    SDL_SetBooleanProperty(props, SDL_PROP_PROCESS_CREATE_BACKGROUND_BOOLEAN, true);
    SDL_Process *process = SDL_CreateProcessWithProperties(props);
    SDL_DestroyProperties(props);
    if (!process) {
        error = std::string("Cannot start the game: ") + SDL_GetError();
        return false;
    }
    SDL_DestroyProcess(process);
    return true;
}

bool game_folder_plausible(const std::string &game) {
    if (game.empty()) return false;
    std::error_code ec;
    fs::path dir = from_utf8(game);
    return fs::is_directory(dir, ec) && fs::is_regular_file(dir / "FlatOut2.exe", ec);
}

bool paths_overlap(const std::string &a, const std::string &b) {
    if (a.empty() || b.empty()) return false;
    std::error_code ec;
    fs::path pa = fs::weakly_canonical(from_utf8(a), ec);
    fs::path pb = fs::weakly_canonical(from_utf8(b), ec);
    if (!pa.has_filename()) pa = pa.parent_path();
    if (!pb.has_filename()) pb = pb.parent_path();
    auto inside = [](const fs::path &inner, const fs::path &outer) {
        auto o = outer.begin(), i = inner.begin();
        for (; o != outer.end(); ++o, ++i) {
            if (i == inner.end() || *i != *o) return false;
        }
        return true;
    };
    return inside(pa, pb) || inside(pb, pa);
}

}  // namespace fo2
