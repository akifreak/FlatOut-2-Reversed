// Detection (VDF parser, Steam/GOG/Heroic/Lutris/Wine roots, the registry behind its interface) on fixture trees
// under a temporary fake home, and the free-space check against a fake probe plus the real one. No SDL, no network.
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <map>
#include <string>

#include "fo2/detect.h"
#include "fo2/space.h"

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <process.h>
#endif

namespace fs = std::filesystem;
static int failures = 0;

#define CHECK(cond)                                                                       \
    do {                                                                                  \
        if (!(cond)) {                                                                    \
            std::fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
            ++failures;                                                                   \
        }                                                                                 \
    } while (0)

static void write(const fs::path &path, const std::string &text = "x") {
    fs::create_directories(path.parent_path());
    std::ofstream out(path, std::ios::binary);
    out << text;
}

// Paths travel as UTF-8 (fs::u8path in, generic_u8string out), never through the Windows ANSI code page.
static fs::path U(const std::string &text) { return fs::u8path(text); }
static std::string slash(const fs::path &p) {
    auto text = p.generic_u8string();
    return std::string(text.begin(), text.end());
}

// A fresh, empty directory that is removed at the end of the test run.
struct Scratch {
    fs::path dir;
    explicit Scratch(const char *name) {
        dir = fs::temp_directory_path() / (std::string("fo2_host_test_") + name);
        std::error_code ec;
        fs::remove_all(dir, ec);
        fs::create_directories(dir);
    }
    ~Scratch() {
        std::error_code ec;
        fs::remove_all(dir, ec);
    }
};

static bool has(const std::vector<fo2::Candidate> &list, const fs::path &path, const char *source = nullptr) {
    std::error_code ec;
    for (const fo2::Candidate &c : list)
        if (fs::equivalent(U(c.path), path, ec) && (!source || c.source == source)) return true;
    return false;
}

// --- VDF ---------------------------------------------------------------------------------------------------------
static void test_vdf() {
    const std::string modern = R"("libraryfolders"
{
	// a comment
	"0"
	{
		"path"		"/home/u/.local/share/Steam"
		"label"		""
		"apps"
		{
			"228980"		"123"
		}
	}
	"1"
	{
		"path"		"D:\\SteamLibrary"
		"apps" { "2990" "5" }
	}
	"contentstatsid"		"-12345"
})";
    auto paths = fo2::steam_library_paths(modern);
    CHECK(paths.size() == 2);
    CHECK(paths.size() == 2 && paths[0] == "/home/u/.local/share/Steam" && paths[1] == "D:\\SteamLibrary");

    const std::string old = "\"LibraryFolders\"\n{\n\t\"TimeNextStatsReport\"\t\"1700000000\"\n\t\"1\"\t\"E:\\\\Games\\\\Steam\"\n"
                            "\t\"2\"\t\"/mnt/games\"\n}\n";
    paths = fo2::steam_library_paths(old);
    CHECK(paths.size() == 2 && paths[0] == "E:\\Games\\Steam" && paths[1] == "/mnt/games");

    // Case does not matter for keys; unquoted tokens, CRLF and tabs are fine.
    paths = fo2::steam_library_paths("libraryfolders\r\n{\r\n 0 { PATH /unquoted/path }\r\n}\r\n");
    CHECK(paths.size() == 1 && paths[0] == "/unquoted/path");

    // Malformed input: never a crash, whatever was readable is kept, no keys means "not found".
    CHECK(fo2::steam_library_paths("").empty());
    CHECK(fo2::steam_library_paths("not a vdf file at all").empty());
    CHECK(fo2::steam_library_paths(std::string("\0\x01\xff garbage \"", 14)).empty());
    CHECK(fo2::steam_library_paths("\"libraryfolders\" { \"0\" { \"path\" \"/a\"").size() == 1);  // cut off
    CHECK(fo2::steam_library_paths("\"libraryfolders\" { \"0\" { \"path\" \"/unterminated").size() == 1);
    CHECK(fo2::steam_library_paths("} } \"libraryfolders\" { \"0\" { \"path\" \"/b\" } }").size() == 1);
    CHECK(fo2::steam_library_paths("\"libraryfolders\" { \"0\" { \"path\" { \"x\" \"y\" } } }").empty());  // wrong shape
    fo2::VdfNode root;
    std::string deep;
    for (int i = 0; i < 5000; ++i) deep += "\"k\" {";
    CHECK(!fo2::parse_vdf(deep, root));  // depth limit, no stack overflow
    CHECK(fo2::parse_vdf("\"a\" \"b\" \"c\" { \"d\" \"e\" }", root));
    CHECK(root.children.size() == 2 && root.find("A")->value == "b" && root.find("c")->find("d")->value == "e");

    const std::string manifest = R"("AppState"
{
	"appid"		"2990"
	"name"		"FlatOut 2"
	"installdir"		"FlatOut 2"
	"StateFlags"		"4"
})";
    CHECK(fo2::steam_install_dir(manifest) == "FlatOut 2");
    CHECK(fo2::steam_install_dir("\"AppState\" { \"appid\" \"2990\" }").empty());
    CHECK(fo2::steam_install_dir("garbage").empty());
    CHECK(std::string(fo2::kSteamAppId) == "2990");
}

// --- Linux roots under a fake home --------------------------------------------------------------------------------
static void test_linux_roots() {
    Scratch tmp("home");
    const fs::path home = tmp.dir / "home";
    fs::create_directories(home);

    // Steam: the default library has the game under the default name; a second library (named by
    // libraryfolders.vdf, with a spaces-and-umlaut path) holds it under an installdir from its manifest.
    const fs::path steam = home / ".local/share/Steam";
    const fs::path second = tmp.dir / U("Zweite Bibliothek \xC3\xA4");
    write(steam / "steamapps/libraryfolders.vdf",
          "\"libraryfolders\"\n{\n\"0\" { \"path\" \"" + slash(steam) + "\" }\n\"1\" { \"path\" \"" + slash(second) +
              "\" }\n\"2\" { \"path\" \"" + slash(tmp.dir / "gone") + "\" }\n}\n");
    write(steam / "steamapps/common/FlatOut 2/FlatOut2.exe");
    write(second / "steamapps/appmanifest_2990.acf", "\"AppState\" { \"appid\" \"2990\" \"installdir\" \"FO2 Moved\" }");
    write(second / "steamapps/common/FO2 Moved/FlatOut2.exe");
#ifndef _WIN32
    fs::create_directories(home / ".steam");
    std::error_code ec;
    fs::create_directory_symlink(steam, home / ".steam/steam", ec);  // the usual link: one folder, listed once
    CHECK(!ec);
#endif
    // GOG, Heroic, Lutris, Wine
    write(home / "GOG Games/FlatOut 2/FlatOut2.exe");
    write(home / "GOG Games/Other Game/Other.exe");
    write(home / "GOG Games/Nested/game/FlatOut2.exe");
    write(home / "Games/Heroic/FlatOut 2/FlatOut2.exe");
    write(home / "Games/flatout2-lutris/drive_c/GOG Games/FlatOut 2/FlatOut2.exe");
    write(home / "Games/plain-folder/FlatOut2.exe");
    write(home / ".wine/drive_c/Program Files (x86)/GOG Galaxy/Games/FlatOut 2/FlatOut2.exe");
    write(home / "Games/Heroic/Prefixes/default/FlatOut 2/drive_c/GOG Games/FlatOut 2/FlatOut2.exe");
    // not candidates: a folder without the exe, a file where a folder belongs
    fs::create_directories(home / "GOG Games/Empty");
    write(home / "Games/not-a-folder", "x");

    fo2::DetectEnv env;
    env.home = slash(home);
    auto found = fo2::detect_games(env);
    CHECK(has(found, steam / "steamapps/common/FlatOut 2", "Steam"));
    CHECK(has(found, second / "steamapps/common/FO2 Moved", "Steam"));
    CHECK(has(found, home / "GOG Games/FlatOut 2", "GOG"));
    CHECK(has(found, home / "GOG Games/Nested/game", "GOG"));
    CHECK(has(found, home / "Games/Heroic/FlatOut 2", "Heroic"));
    CHECK(has(found, home / "Games/plain-folder", "Lutris"));
    CHECK(has(found, home / "Games/flatout2-lutris/drive_c/GOG Games/FlatOut 2", "Wine (GOG)"));
    CHECK(has(found, home / ".wine/drive_c/Program Files (x86)/GOG Galaxy/Games/FlatOut 2", "Wine (GOG Galaxy)"));
    CHECK(has(found, home / "Games/Heroic/Prefixes/default/FlatOut 2/drive_c/GOG Games/FlatOut 2", "Wine (GOG)"));
    CHECK(!has(found, home / "GOG Games/Empty"));
    CHECK(!has(found, home / "GOG Games/Other Game"));
    CHECK(found.size() == 9);  // exactly these: each folder once, even through the symlink
    CHECK(!found.empty() && found.front().source == "Steam");

    // XDG_DATA_HOME elsewhere
    Scratch tmp2("xdg");
    write(tmp2.dir / "data/Steam/steamapps/common/FlatOut 2/FlatOut2.exe");
    fo2::DetectEnv xdg;
    xdg.home = slash(tmp2.dir / "empty-home");
    xdg.xdg_data_home = slash(tmp2.dir / "data");
    found = fo2::detect_games(xdg);
    CHECK(found.size() == 1 && has(found, tmp2.dir / "data/Steam/steamapps/common/FlatOut 2", "Steam"));

    // Flatpak Steam, and a manifest whose installdir tries to leave common/ (the default name is used instead)
    Scratch tmp3("flatpak");
    const fs::path flat = tmp3.dir / ".var/app/com.valvesoftware.Steam/.local/share/Steam";
    write(flat / "steamapps/appmanifest_2990.acf", "\"AppState\" { \"installdir\" \"../../escape\" }");
    write(flat / "steamapps/common/FlatOut 2/FlatOut2.exe");
    write(flat / "escape/FlatOut2.exe");
    fo2::DetectEnv fp;
    fp.home = slash(tmp3.dir);
    found = fo2::detect_games(fp);
    CHECK(found.size() == 1 && has(found, flat / "steamapps/common/FlatOut 2", "Steam"));

    // Nothing there at all, no home, unreadable library list
    Scratch tmp4("none");
    fo2::DetectEnv none;
    none.home = slash(tmp4.dir);
    CHECK(fo2::detect_games(none).empty());
    none.home.clear();
    CHECK(fo2::detect_games(none).empty());
    write(tmp4.dir / ".local/share/Steam/steamapps/libraryfolders.vdf", std::string("\xff\xfe\0\0 junk", 9));
    none.home = slash(tmp4.dir);
    CHECK(fo2::detect_games(none).empty());
}

// --- Windows logic with a fake registry ---------------------------------------------------------------------------
class FakeRegistry : public fo2::Registry {
public:
    std::map<std::string, std::string> values;  // "<hive>|<key>|<value>"
    std::map<std::string, std::vector<std::string>> keys;
    static std::string name(fo2::Hive h, const std::string &key, const std::string &value) {
        return std::string(h == fo2::Hive::CurrentUser ? "U" : "M") + "|" + key + "|" + value;
    }
    bool read_string(fo2::Hive h, const std::string &key, const std::string &value, std::string &out) const override {
        auto it = values.find(name(h, key, value));
        if (it == values.end()) return false;
        out = it->second;
        return true;
    }
    std::vector<std::string> subkeys(fo2::Hive h, const std::string &key) const override {
        auto it = keys.find(name(h, key, ""));
        return it == keys.end() ? std::vector<std::string>{} : it->second;
    }
};

static void test_windows_logic() {
    Scratch tmp("win");
    const fs::path steam = tmp.dir / "Steam";
    write(steam / "steamapps/libraryfolders.vdf",
          "\"libraryfolders\" { \"0\" { \"path\" \"" + slash(steam) + "\" } \"1\" { \"path\" \"" +
              slash(tmp.dir / "D Lib") + "\" } }");
    write(steam / "steamapps/common/FlatOut 2/FlatOut2.exe");
    write(tmp.dir / "D Lib/steamapps/appmanifest_2990.acf", "\"AppState\" { \"installdir\" \"FlatOut2Custom\" }");
    write(tmp.dir / "D Lib/steamapps/common/FlatOut2Custom/FlatOut2.exe");
    write(tmp.dir / "GOG/one/FlatOut2.exe");
    write(tmp.dir / "GOG/two/Other.exe");
    write(tmp.dir / "PF/GOG Galaxy/Games/FlatOut 2/FlatOut2.exe");
    write(tmp.dir / "PF/Steam/steamapps/common/FlatOut 2/FlatOut2.exe");

    FakeRegistry reg;
    reg.values["U|Software\\Valve\\Steam|SteamPath"] = slash(steam);
    const std::string games = "SOFTWARE\\WOW6432Node\\GOG.com\\Games";
    reg.keys["M|" + games + "|"] = {"1207658930", "1207658931", "9999"};
    reg.values["M|" + games + "\\1207658930|path"] = slash(tmp.dir / "GOG/one");
    reg.values["M|" + games + "\\1207658931|path"] = slash(tmp.dir / "GOG/two");  // no FlatOut2.exe: not a candidate
    // 9999 has no path value at all

    fo2::DetectEnv env;
    env.windows = true;
    env.registry = &reg;
    env.windows_program_dirs = {slash(tmp.dir / "PF")};
    auto found = fo2::detect_games(env);
    CHECK(has(found, steam / "steamapps/common/FlatOut 2", "Steam"));
    CHECK(has(found, tmp.dir / "D Lib/steamapps/common/FlatOut2Custom", "Steam"));
    CHECK(has(found, tmp.dir / "GOG/one", "GOG"));
    CHECK(has(found, tmp.dir / "PF/GOG Galaxy/Games/FlatOut 2", "GOG"));
    CHECK(has(found, tmp.dir / "PF/Steam/steamapps/common/FlatOut 2", "Steam"));
    CHECK(!has(found, tmp.dir / "GOG/two"));
    CHECK(found.size() == 5);

    // The HKLM fallback for Steam, and an empty registry with no program folders
    FakeRegistry reg2;
    reg2.values["M|SOFTWARE\\WOW6432Node\\Valve\\Steam|InstallPath"] = slash(steam);
    fo2::DetectEnv env2;
    env2.windows = true;
    env2.registry = &reg2;
    found = fo2::detect_games(env2);
    CHECK(found.size() == 2);  // both libraries of that Steam's list
    FakeRegistry empty;
    env2.registry = &empty;
    CHECK(fo2::detect_games(env2).empty());
    env2.registry = nullptr;
    CHECK(fo2::detect_games(env2).empty());
}

#ifdef _WIN32
// The real registry class, against a key this test creates and deletes (HKCU\Software\fo2recomp_host_test_<pid>).
static void test_real_registry() {
    const std::string key = "Software\\fo2recomp_host_test_" + std::to_string((long)_getpid());
    HKEY handle = nullptr, child = nullptr;
    CHECK(RegCreateKeyExA(HKEY_CURRENT_USER, key.c_str(), 0, nullptr, 0, KEY_ALL_ACCESS | KEY_WOW64_64KEY, nullptr,
                          &handle, nullptr) == ERROR_SUCCESS);
    if (!handle) return;
    const wchar_t path[] = L"C:\\Spiele\\Fl\u00f6ut 2";
    CHECK(RegSetValueExW(handle, L"path", 0, REG_SZ, (const BYTE *)path, sizeof path) == ERROR_SUCCESS);
    CHECK(RegSetValueExW(handle, L"number", 0, REG_DWORD, (const BYTE *)"\x01\0\0\0", 4) == ERROR_SUCCESS);
    CHECK(RegCreateKeyExA(handle, "1207658930", 0, nullptr, 0, KEY_ALL_ACCESS | KEY_WOW64_64KEY, nullptr, &child,
                          nullptr) == ERROR_SUCCESS);
    if (child) RegCloseKey(child);
    auto reg = fo2::make_system_registry();
    std::string value;
    CHECK(reg->read_string(fo2::Hive::CurrentUser, key, "path", value));
    CHECK(value == "C:\\Spiele\\Fl\xC3\xB6ut 2");
    CHECK(!reg->read_string(fo2::Hive::CurrentUser, key, "number", value));   // not a string
    CHECK(!reg->read_string(fo2::Hive::CurrentUser, key, "missing", value));
    CHECK(!reg->read_string(fo2::Hive::CurrentUser, key + "_nokey", "path", value));
    auto names = reg->subkeys(fo2::Hive::CurrentUser, key);
    CHECK(names.size() == 1 && names[0] == "1207658930");
    CHECK(reg->subkeys(fo2::Hive::CurrentUser, key + "_nokey").empty());
    RegCloseKey(handle);
    RegDeleteTreeA(HKEY_CURRENT_USER, key.c_str());
}
#endif

// --- Free space ---------------------------------------------------------------------------------------------------
class FakeProbe : public fo2::SpaceProbe {
public:
    std::map<std::string, uint64_t> free;
    std::map<std::string, std::string> volume;
    bool free_bytes(const std::string &path, uint64_t &bytes) const override {
        auto it = free.find(path);
        if (it == free.end()) return false;
        bytes = it->second;
        return true;
    }
    std::string volume_id(const std::string &path) const override {
        auto it = volume.find(path);
        return it == volume.end() ? std::string() : it->second;
    }
};

static void test_space() {
    using fo2::kGiB;
    CHECK(fo2::format_bytes(8 * kGiB) == "8.6 GB");
    CHECK(fo2::format_bytes(640ull * 1000 * 1000) == "640 MB");
    CHECK(fo2::format_bytes(0) == "0 MB");

    FakeProbe p;
    p.free = {{"W", 100 * kGiB}, {"I", 100 * kGiB}};
    p.volume = {{"W", "a"}, {"I", "b"}};
    auto r = fo2::check_free_space("W", "I", 8 * kGiB, 4 * kGiB, p);
    CHECK(r.ok && r.checked && !r.same_volume);

    p.free["W"] = 5 * kGiB;  // work short, install fine
    r = fo2::check_free_space("W", "I", 8 * kGiB, 4 * kGiB, p);
    CHECK(!r.ok);
    CHECK(r.message.find("work folder (W)") != std::string::npos && r.message.find("8.6 GB needed, 5.4 GB free") != std::string::npos);
    CHECK(r.message.find("install folder") == std::string::npos);

    p.free["I"] = kGiB;  // both short: both are named
    r = fo2::check_free_space("W", "I", 8 * kGiB, 4 * kGiB, p);
    CHECK(!r.ok && r.message.find("work folder") != std::string::npos && r.message.find("install folder") != std::string::npos);

    // one volume: the needs add up; 11 GiB free is enough for 8 and not for 8 + 4
    p.volume["I"] = "a";
    p.free["W"] = p.free["I"] = 11 * kGiB;
    r = fo2::check_free_space("W", "I", 8 * kGiB, 4 * kGiB, p);
    CHECK(!r.ok && r.same_volume);
    CHECK(r.message.find("same drive") != std::string::npos);
    CHECK(r.message.find("12.9 GB together") != std::string::npos);
    CHECK(r.message.find("only 11.8 GB is free") != std::string::npos);
    CHECK(r.message.find("Free up about 1.1 GB") != std::string::npos);
    CHECK(fo2::check_free_space("W", "I", 6 * kGiB, 4 * kGiB, p).ok);   // 10 GiB < 11 GiB
    CHECK(fo2::check_free_space("W", "I", 7 * kGiB, 4 * kGiB, p).ok);   // exactly 11 GiB fits
    CHECK(!fo2::check_free_space("W", "I", 7 * kGiB + 1, 4 * kGiB, p).ok);  // one byte over

    // unknown volume ids count as one volume; unreadable free space does not block
    p.volume.clear();
    CHECK(fo2::check_free_space("W", "I", 8 * kGiB, 4 * kGiB, p).same_volume);
    r = fo2::check_free_space("W", "nowhere", 8 * kGiB, 4 * kGiB, p);
    CHECK(r.ok && !r.checked && r.message.find("nowhere") != std::string::npos);

    // the real probe: a folder that does not exist yet is measured at its parent; two such folders share a volume
    Scratch tmp("space");
    const std::string w = slash(tmp.dir / "not/yet/work"), i = slash(tmp.dir / "install");
    uint64_t bytes = 0;
    CHECK(fo2::system_space_probe().free_bytes(w, bytes) && bytes > 0);
    CHECK(!fo2::system_space_probe().volume_id(w).empty());
    CHECK(fo2::system_space_probe().volume_id(w) == fo2::system_space_probe().volume_id(i));
    r = fo2::check_free_space(w, i, 1, 1);
    CHECK(r.ok && r.checked && r.same_volume);
    r = fo2::check_free_space(w, i, ~0ull / 4, ~0ull / 4);  // far more than any disk
    CHECK(!r.ok);
}

#define RUN(test)                               \
    do {                                        \
        std::fprintf(stderr, "-- %s\n", #test); \
        std::fflush(stderr);                    \
        test();                                 \
    } while (0)

int main() {
    RUN(test_vdf);
    RUN(test_linux_roots);
    RUN(test_windows_logic);
#ifdef _WIN32
    RUN(test_real_registry);
#endif
    RUN(test_space);
    if (failures) std::fprintf(stderr, "%d check(s) failed\n", failures);
    else std::puts("host tests passed");
    return failures ? 1 : 0;
}
