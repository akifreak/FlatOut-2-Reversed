// Free disk space before a build (docs/launcher.md, "Where things live"). std::filesystem only, no SDL.
#pragma once

#include <cstdint>
#include <string>

namespace fo2 {

// PROVISIONAL peak sizes, until the stable gate (tools/release/gate.sh, round 4 G) reports the real peak disk use of
// the work and install folders. Estimated from this checkout: generated C and objects (build/gen alone is 324 MB),
// the lift's intermediate files and the compile tree; the installed game is the 2.4 GB archive plus the executable
// and libraries (fo2build.py `install_files`). The game's own folder is read, never written, and linked or copied
// into `<out>/gamedata` by W4's install: a copy would add the game's size (about 3.5 GB) to the install folder.
constexpr uint64_t kGiB = 1024ull * 1024 * 1024;
constexpr uint64_t kProvisionalWorkBytes = 8 * kGiB;     // PROVISIONAL
constexpr uint64_t kProvisionalInstallBytes = 4 * kGiB;  // PROVISIONAL

// Where the numbers come from; tests replace it.
class SpaceProbe {
public:
    virtual ~SpaceProbe() = default;
    // Bytes a normal user can still write below `path` (the nearest existing folder above it). False if unknown.
    virtual bool free_bytes(const std::string &path, uint64_t &bytes) const = 0;
    // Names the drive/filesystem `path` lives on; equal ids mean the same free space. Empty if unknown.
    virtual std::string volume_id(const std::string &path) const = 0;
};
const SpaceProbe &system_space_probe();

struct SpaceReport {
    bool ok = true;           // false: the build should not start
    bool checked = true;      // false: the free space could not be read (ok stays true)
    bool same_volume = false;
    uint64_t need_work = 0, need_install = 0, free_work = 0, free_install = 0;
    std::string message;      // plain words; empty when there is nothing to say
};

// Both folders on one volume: their needs are added and compared with its free space once. Otherwise each is
// compared on its own. Folders that do not exist yet are measured at their nearest existing parent.
SpaceReport check_free_space(const std::string &work, const std::string &install, uint64_t need_work,
                             uint64_t need_install, const SpaceProbe &probe = system_space_probe());

// "8.6 GB", "640 MB" (decimal units, one decimal for GB).
std::string format_bytes(uint64_t bytes);

}  // namespace fo2
