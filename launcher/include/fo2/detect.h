// Finding the player's FlatOut 2 (docs/launcher.md, "Finding the game"). Candidates only fill a list: a folder that
// exists and holds FlatOut2.exe. `fo2build.py --check-game` is the judge of the version and the files; nothing here
// reads anything else from a candidate, and nothing is sent anywhere. No SDL in here (std and, on Windows, the registry).
#pragma once

#include <memory>
#include <string>
#include <vector>

namespace fo2 {

// Steam's app id of FlatOut 2 (store.steampowered.com/app/2990, "FlatOut 2"; appmanifest_2990.acf).
constexpr const char *kSteamAppId = "2990";
// What Steam names the install folder when the manifest cannot be read.
constexpr const char *kSteamDefaultInstallDir = "FlatOut 2";

// --- Valve's text format (libraryfolders.vdf, appmanifest_<id>.acf) -------------------------------------------------
// "key" "value" pairs and "key" { ... } sections, // comments, \\ \" \n \t escapes, unquoted tokens tolerated.
struct VdfNode {
    std::string key;
    std::string value;                // for a pair
    bool section = false;             // true for "key" { ... }
    std::vector<VdfNode> children;
    // First child with this key, ASCII case-insensitive (Steam writes "LibraryFolders" and "libraryfolders").
    const VdfNode *find(const std::string &name) const;
};
// Never throws and never fails hard: whatever was understood ends up in `root` (a section holding the top-level
// entries). The return value only says whether the whole text was well-formed.
bool parse_vdf(const std::string &text, VdfNode &root);

// Every library folder named by libraryfolders.vdf, both formats (the old "1" "D:\\Lib" lines and the new numbered
// sections with "path"). Empty for text that holds none.
std::vector<std::string> steam_library_paths(const std::string &libraryfolders_text);
// installdir of an appmanifest; empty if missing.
std::string steam_install_dir(const std::string &appmanifest_text);

// --- The Windows registry behind an interface ---------------------------------------------------------------------
enum class Hive { CurrentUser, LocalMachine };
class Registry {
public:
    virtual ~Registry() = default;
    // A string value (REG_SZ/REG_EXPAND_SZ). Keys are `Software\Valve\Steam` style, 64-bit view.
    virtual bool read_string(Hive hive, const std::string &key, const std::string &value, std::string &out) const = 0;
    virtual std::vector<std::string> subkeys(Hive hive, const std::string &key) const = 0;
};
// The real registry on Windows; elsewhere one that holds nothing.
std::unique_ptr<Registry> make_system_registry();

// --- Detection -----------------------------------------------------------------------------------------------------
struct Candidate {
    std::string path;    // the game folder (holds FlatOut2.exe)
    std::string source;  // "Steam", "GOG", "Heroic", "Lutris", "Wine (GOG Galaxy)": shown next to the path
};

struct DetectEnv {
    std::string home;            // Linux: the user's home; Windows: the user profile (unused unless the registry is empty)
    std::string xdg_data_home;   // may be empty: <home>/.local/share
    bool windows = false;        // use the registry and Program Files instead of the Linux roots
    const Registry *registry = nullptr;
    std::vector<std::string> windows_program_dirs;  // "Program Files (x86)" and friends, checked after the registry
};
// HOME / XDG_DATA_HOME / ProgramFiles(x86) of this process, for the platform it runs on.
DetectEnv system_detect_env(const Registry *registry);

// Candidates in a fixed order (Steam, GOG, Heroic, Lutris, Wine prefixes), each folder once.
std::vector<Candidate> detect_games(const DetectEnv &env);

// A folder that exists and holds FlatOut2.exe (the cheap test candidates must pass).
bool has_flatout2_exe(const std::string &folder);

}  // namespace fo2
