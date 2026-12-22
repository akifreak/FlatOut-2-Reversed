#include "fo2/detect.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <set>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#endif

namespace fs = std::filesystem;

namespace fo2 {
namespace {

fs::path from_utf8(const std::string &text) { return fs::u8path(text); }

std::string to_utf8(const fs::path &path) {
    auto text = path.generic_u8string();
    return std::string(text.begin(), text.end());
}

std::string lower(std::string text) {
    for (char &c : text) c = (char)std::tolower((unsigned char)c);
    return text;
}

constexpr size_t kMaxVdfBytes = 4u << 20;  // a library list is a few KB; refuse to read a huge file
constexpr int kMaxDepth = 32;
constexpr size_t kMaxEntries = 512;        // per folder listing

// --- VDF -----------------------------------------------------------------------------------------------------------
struct Lexer {
    explicit Lexer(const std::string &text) : s(text) {}
    const std::string &s;
    size_t i = 0;
    bool bad = false;
    enum Kind { End, Text, Open, Close } kind = End;
    std::string text;

    void next() {
        for (;;) {
            while (i < s.size() && std::isspace((unsigned char)s[i])) ++i;
            if (i + 1 < s.size() && s[i] == '/' && s[i + 1] == '/') {
                while (i < s.size() && s[i] != '\n') ++i;
                continue;
            }
            break;
        }
        text.clear();
        if (i >= s.size()) { kind = End; return; }
        char c = s[i];
        if (c == '{') { ++i; kind = Open; return; }
        if (c == '}') { ++i; kind = Close; return; }
        kind = Text;
        if (c == '"') {
            ++i;
            for (;;) {
                if (i >= s.size()) { bad = true; return; }  // unterminated: keep what there is
                char d = s[i++];
                if (d == '"') return;
                if (d == '\\' && i < s.size()) {
                    char e = s[i++];
                    switch (e) {
                    case 'n': text += '\n'; break;
                    case 't': text += '\t'; break;
                    case '\\': text += '\\'; break;
                    case '"': text += '"'; break;
                    default: text += '\\'; text += e; break;
                    }
                } else {
                    text += d;
                }
            }
        }
        while (i < s.size() && !std::isspace((unsigned char)s[i]) && s[i] != '"' && s[i] != '{' && s[i] != '}')
            text += s[i++];
    }
};

// Entries of a section up to its closing brace (or the end of the text).
void parse_section(Lexer &lex, VdfNode &into, int depth) {
    for (;;) {
        lex.next();
        if (lex.kind == Lexer::End) return;
        if (lex.kind == Lexer::Close) {
            if (depth == 0) { lex.bad = true; continue; }  // a stray brace at the top: skip it, keep reading
            return;
        }
        if (lex.kind == Lexer::Open) { lex.bad = true; continue; }  // a brace without a key
        VdfNode node;
        node.key = lex.text;
        lex.next();
        if (lex.kind == Lexer::Text) {
            node.value = lex.text;
        } else if (lex.kind == Lexer::Open) {
            node.section = true;
            if (depth >= kMaxDepth) { lex.bad = true; lex.i = lex.s.size(); }
            else parse_section(lex, node, depth + 1);
        } else {  // a key at the end of the text, or "key" }
            lex.bad = true;
            into.children.push_back(std::move(node));
            if (lex.kind == Lexer::Close && depth > 0) return;
            if (lex.kind == Lexer::End) return;
            continue;
        }
        into.children.push_back(std::move(node));
    }
}

bool all_digits(const std::string &text) {
    return !text.empty() && std::all_of(text.begin(), text.end(), [](char c) { return std::isdigit((unsigned char)c) != 0; });
}

std::string read_file(const fs::path &path) {
    std::error_code ec;
    if (!fs::is_regular_file(path, ec)) return {};
    auto size = fs::file_size(path, ec);
    if (ec || size > kMaxVdfBytes) return {};
    std::ifstream in(path, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

// --- Folders -------------------------------------------------------------------------------------------------------
std::vector<fs::path> subdirs(const fs::path &dir) {
    std::vector<fs::path> out;
    std::error_code ec;
    if (!fs::is_directory(dir, ec)) return out;
    fs::directory_iterator it(dir, fs::directory_options::skip_permission_denied, ec), end;
    for (; !ec && it != end && out.size() < kMaxEntries; it.increment(ec)) {
        std::error_code e2;
        if (it->is_directory(e2)) out.push_back(it->path());
    }
    std::sort(out.begin(), out.end());
    return out;
}

struct Collector {
    std::vector<Candidate> found;
    std::set<std::string> seen;

    void add(const fs::path &folder, const std::string &source) {
        if (!has_flatout2_exe(to_utf8(folder))) return;
        std::error_code ec;
        fs::path canonical = fs::weakly_canonical(folder, ec);
        std::string key = to_utf8(ec ? folder : canonical);
#ifdef _WIN32
        key = lower(key);
#endif
        if (!seen.insert(key).second) return;
        found.push_back({to_utf8(folder), source});
    }
};

// <root>/<name>/FlatOut2.exe and <root>/<name>/game/FlatOut2.exe
void scan_install_root(Collector &out, const fs::path &root, const std::string &source) {
    for (const fs::path &dir : subdirs(root)) {
        out.add(dir, source);
        out.add(dir / "game", source);
    }
}

void steam_libraries(Collector &out, const fs::path &steam_root) {
    std::vector<fs::path> libraries{steam_root};
    std::string text = read_file(steam_root / "steamapps" / "libraryfolders.vdf");
    if (text.empty()) text = read_file(steam_root / "config" / "libraryfolders.vdf");  // older clients
    for (const std::string &path : steam_library_paths(text)) libraries.push_back(from_utf8(path));
    for (const fs::path &library : libraries) {
        fs::path apps = library / "steamapps";
        std::string install = steam_install_dir(read_file(apps / (std::string("appmanifest_") + kSteamAppId + ".acf")));
        // installdir comes from a file we do not control: one plain folder name, nothing that leaves common/
        if (install.empty() || install.find('/') != std::string::npos || install.find('\\') != std::string::npos ||
            install == "." || install == "..")
            install = kSteamDefaultInstallDir;
        out.add(apps / "common" / from_utf8(install), "Steam");
    }
}

}  // namespace

const VdfNode *VdfNode::find(const std::string &name) const {
    const std::string wanted = lower(name);
    for (const VdfNode &child : children)
        if (lower(child.key) == wanted) return &child;
    return nullptr;
}

bool parse_vdf(const std::string &text, VdfNode &root) {
    root = VdfNode{};
    root.section = true;
    Lexer lex(text);
    parse_section(lex, root, 0);
    return !lex.bad;
}

std::vector<std::string> steam_library_paths(const std::string &text) {
    VdfNode root;
    parse_vdf(text, root);
    std::vector<std::string> paths;
    const VdfNode *folders = root.find("libraryfolders");
    if (!folders || !folders->section) return paths;
    for (const VdfNode &entry : folders->children) {
        if (!all_digits(entry.key)) continue;  // contentstatsid, TimeNextStatsReport, ...
        if (!entry.section) {
            if (!entry.value.empty()) paths.push_back(entry.value);  // old format: "1" "D:\\SteamLibrary"
        } else if (const VdfNode *path = entry.find("path")) {
            if (!path->section && !path->value.empty()) paths.push_back(path->value);
        }
    }
    return paths;
}

std::string steam_install_dir(const std::string &text) {
    VdfNode root;
    parse_vdf(text, root);
    const VdfNode *state = root.find("AppState");
    if (!state || !state->section) return {};
    const VdfNode *dir = state->find("installdir");
    return dir && !dir->section ? dir->value : std::string();
}

bool has_flatout2_exe(const std::string &folder) {
    if (folder.empty()) return false;
    std::error_code ec;
    fs::path dir = from_utf8(folder);
    return fs::is_directory(dir, ec) && fs::is_regular_file(dir / "FlatOut2.exe", ec);
}

// --- The registry --------------------------------------------------------------------------------------------------
#ifdef _WIN32
namespace {

std::wstring widen(const std::string &text) {
    if (text.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, 0, text.data(), (int)text.size(), nullptr, 0);
    std::wstring out((size_t)n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.data(), (int)text.size(), out.data(), n);
    return out;
}

std::string narrow(const std::wstring &text) {
    if (text.empty()) return {};
    int n = WideCharToMultiByte(CP_UTF8, 0, text.data(), (int)text.size(), nullptr, 0, nullptr, nullptr);
    std::string out((size_t)n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.data(), (int)text.size(), out.data(), n, nullptr, nullptr);
    return out;
}

class WindowsRegistry : public Registry {
public:
    bool read_string(Hive hive, const std::string &key, const std::string &value, std::string &out) const override {
        HKEY handle = nullptr;
        if (RegOpenKeyExW(root(hive), widen(key).c_str(), 0, KEY_READ | KEY_WOW64_64KEY, &handle) != ERROR_SUCCESS)
            return false;
        DWORD type = 0, bytes = 0;
        std::wstring wide_value = widen(value);
        bool ok = false;
        if (RegQueryValueExW(handle, wide_value.c_str(), nullptr, &type, nullptr, &bytes) == ERROR_SUCCESS &&
            (type == REG_SZ || type == REG_EXPAND_SZ) && bytes > 0 && bytes < (1u << 20)) {
            std::wstring buffer(bytes / sizeof(wchar_t) + 1, L'\0');
            DWORD size = bytes;
            if (RegQueryValueExW(handle, wide_value.c_str(), nullptr, &type, (LPBYTE)buffer.data(), &size) ==
                ERROR_SUCCESS) {
                buffer.resize(size / sizeof(wchar_t));
                while (!buffer.empty() && buffer.back() == L'\0') buffer.pop_back();
                out = narrow(buffer);
                ok = !out.empty();
            }
        }
        RegCloseKey(handle);
        return ok;
    }

    std::vector<std::string> subkeys(Hive hive, const std::string &key) const override {
        std::vector<std::string> names;
        HKEY handle = nullptr;
        if (RegOpenKeyExW(root(hive), widen(key).c_str(), 0, KEY_READ | KEY_WOW64_64KEY, &handle) != ERROR_SUCCESS)
            return names;
        for (DWORD index = 0; names.size() < kMaxEntries; ++index) {
            wchar_t name[256];
            DWORD length = 256;
            if (RegEnumKeyExW(handle, index, name, &length, nullptr, nullptr, nullptr, nullptr) != ERROR_SUCCESS) break;
            names.push_back(narrow(std::wstring(name, length)));
        }
        RegCloseKey(handle);
        return names;
    }

private:
    static HKEY root(Hive hive) { return hive == Hive::CurrentUser ? HKEY_CURRENT_USER : HKEY_LOCAL_MACHINE; }
};

}  // namespace
std::unique_ptr<Registry> make_system_registry() { return std::make_unique<WindowsRegistry>(); }
#else
namespace {
class EmptyRegistry : public Registry {
public:
    bool read_string(Hive, const std::string &, const std::string &, std::string &) const override { return false; }
    std::vector<std::string> subkeys(Hive, const std::string &) const override { return {}; }
};
}  // namespace
std::unique_ptr<Registry> make_system_registry() { return std::make_unique<EmptyRegistry>(); }
#endif

// --- Detection -----------------------------------------------------------------------------------------------------
DetectEnv system_detect_env(const Registry *registry) {
    DetectEnv env;
    auto get = [](const char *name) {
        const char *value = std::getenv(name);
        return std::string(value ? value : "");
    };
    env.home = get("HOME");
    if (env.home.empty()) env.home = get("USERPROFILE");
    env.xdg_data_home = get("XDG_DATA_HOME");
    env.registry = registry;
#ifdef _WIN32
    env.windows = true;
    for (const char *name : {"ProgramFiles(x86)", "ProgramFiles", "ProgramW6432"}) {
        std::string dir = get(name);
        if (!dir.empty() && std::find(env.windows_program_dirs.begin(), env.windows_program_dirs.end(), dir) ==
                               env.windows_program_dirs.end())
            env.windows_program_dirs.push_back(dir);
    }
#endif
    return env;
}

std::vector<Candidate> detect_games(const DetectEnv &env) {
    Collector out;
    const fs::path home = from_utf8(env.home);

    if (env.windows) {
        std::vector<fs::path> steam_roots;
        std::string value;
        if (env.registry) {
            if (env.registry->read_string(Hive::CurrentUser, "Software\\Valve\\Steam", "SteamPath", value))
                steam_roots.push_back(from_utf8(value));
            if (env.registry->read_string(Hive::LocalMachine, "SOFTWARE\\WOW6432Node\\Valve\\Steam", "InstallPath", value))
                steam_roots.push_back(from_utf8(value));
        }
        for (const std::string &dir : env.windows_program_dirs) steam_roots.push_back(from_utf8(dir) / "Steam");
        for (const fs::path &root : steam_roots) steam_libraries(out, root);

        // GOG lists more than one id per edition: every subkey is looked at, none is hard-coded.
        if (env.registry) {
            const std::string games = "SOFTWARE\\WOW6432Node\\GOG.com\\Games";
            for (const std::string &id : env.registry->subkeys(Hive::LocalMachine, games))
                if (env.registry->read_string(Hive::LocalMachine, games + "\\" + id, "path", value))
                    out.add(from_utf8(value), "GOG");
        }
        for (const std::string &dir : env.windows_program_dirs) scan_install_root(out, from_utf8(dir) / "GOG Galaxy" / "Games", "GOG");
        return out.found;
    }

    if (home.empty()) return out.found;
    fs::path data = env.xdg_data_home.empty() ? home / ".local" / "share" : from_utf8(env.xdg_data_home);
    for (const fs::path &root : {home / ".steam" / "steam", home / ".steam" / "root", data / "Steam",
                                 home / ".var" / "app" / "com.valvesoftware.Steam" / ".local" / "share" / "Steam"})
        steam_libraries(out, root);

    scan_install_root(out, home / "GOG Games", "GOG");
    scan_install_root(out, home / "Games" / "Heroic", "Heroic");
    scan_install_root(out, home / "Games", "Lutris");

    // Wine prefixes: ~/.wine, Lutris prefixes (~/Games/<name>), Heroic's (~/Games/Heroic/Prefixes/<...>/<name>)
    std::vector<fs::path> prefixes{home / ".wine"};
    for (const fs::path &dir : subdirs(home / "Games")) prefixes.push_back(dir);
    for (const fs::path &dir : subdirs(home / "Games" / "Heroic" / "Prefixes")) {
        prefixes.push_back(dir);
        for (const fs::path &inner : subdirs(dir)) prefixes.push_back(inner);
    }
    for (const fs::path &prefix : prefixes) {
        scan_install_root(out, prefix / "drive_c" / "GOG Games", "Wine (GOG)");
        scan_install_root(out, prefix / "drive_c" / "Program Files (x86)" / "GOG Galaxy" / "Games", "Wine (GOG Galaxy)");
        out.add(prefix / "drive_c" / "Program Files (x86)" / "Steam" / "steamapps" / "common" / kSteamDefaultInstallDir,
                "Wine (Steam)");
    }
    return out.found;
}

}  // namespace fo2
