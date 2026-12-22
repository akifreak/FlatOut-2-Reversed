#include "fo2/space.h"

#include <cctype>
#include <cstdio>
#include <filesystem>

#ifndef _WIN32
#include <sys/stat.h>
#endif

namespace fs = std::filesystem;

namespace fo2 {
namespace {

fs::path existing_ancestor(const std::string &path) {
    std::error_code ec;
    fs::path p = fs::absolute(fs::u8path(path), ec);
    if (ec) return {};
    p = p.lexically_normal();
    while (!p.empty() && !fs::exists(p, ec)) {
        fs::path parent = p.parent_path();
        if (parent == p) return {};
        p = parent;
    }
    return p;
}

class SystemProbe : public SpaceProbe {
public:
    bool free_bytes(const std::string &path, uint64_t &bytes) const override {
        fs::path dir = existing_ancestor(path);
        if (dir.empty()) return false;
        std::error_code ec;
        fs::space_info info = fs::space(dir, ec);
        if (ec || info.available == static_cast<std::uintmax_t>(-1)) return false;
        bytes = info.available;
        return true;
    }

    std::string volume_id(const std::string &path) const override {
        fs::path dir = existing_ancestor(path);
        if (dir.empty()) return {};
#ifdef _WIN32
        // The drive letter or UNC share. A mounted folder on another volume is not noticed (it is counted as the
        // same drive, which only makes the check stricter).
        std::string root = dir.root_name().generic_string();
        for (char &c : root) c = (char)std::tolower((unsigned char)c);
        return root;
#else
        struct stat st;
        if (stat(dir.c_str(), &st) != 0) return {};
        return std::to_string((unsigned long long)st.st_dev);
#endif
    }
};

std::string need_text(const char *what, const std::string &path, uint64_t need, uint64_t have) {
    return std::string("Not enough free space for the ") + what + " (" + path + "): about " + format_bytes(need) +
           " needed, " + format_bytes(have) + " free.";
}

}  // namespace

const SpaceProbe &system_space_probe() {
    static const SystemProbe probe;
    return probe;
}

std::string format_bytes(uint64_t bytes) {
    char buffer[32];
    if (bytes >= 1000ull * 1000 * 1000) std::snprintf(buffer, sizeof buffer, "%.1f GB", bytes / 1e9);
    else std::snprintf(buffer, sizeof buffer, "%llu MB", (unsigned long long)(bytes / 1000000ull));
    return buffer;
}

SpaceReport check_free_space(const std::string &work, const std::string &install, uint64_t need_work,
                             uint64_t need_install, const SpaceProbe &probe) {
    SpaceReport r;
    r.need_work = need_work;
    r.need_install = need_install;
    bool have_work = probe.free_bytes(work, r.free_work);
    bool have_install = probe.free_bytes(install, r.free_install);
    if (!have_work || !have_install) {
        r.checked = false;
        r.message = std::string("Cannot read the free space of ") + (have_work ? install : work) +
                    "; make sure about " + format_bytes(need_work + need_install) + " are free.";
        return r;
    }
    std::string work_id = probe.volume_id(work), install_id = probe.volume_id(install);
    // Unknown ids count as one volume: adding the two needs can only make the check stricter.
    r.same_volume = work_id.empty() || install_id.empty() || work_id == install_id;
    if (r.same_volume) {
        const uint64_t need = need_work + need_install;
        const uint64_t have = r.free_work < r.free_install ? r.free_work : r.free_install;
        if (need > have) {
            r.ok = false;
            r.message = "Not enough free space: the work folder (" + work + ") and the install folder (" + install +
                        ") are on the same drive and need about " + format_bytes(need) + " together, but only " +
                        format_bytes(have) + " is free. Free up about " + format_bytes(need - have) +
                        " or choose a folder on another drive.";
        } else {
            r.message = "About " + format_bytes(need) + " of " + format_bytes(have) + " free space will be used.";
        }
        return r;
    }
    std::string problems;
    if (need_work > r.free_work) problems += need_text("work folder", work, need_work, r.free_work);
    if (need_install > r.free_install) {
        if (!problems.empty()) problems += "\n";
        problems += need_text("install folder", install, need_install, r.free_install);
    }
    if (!problems.empty()) {
        r.ok = false;
        r.message = problems + " Free up space or choose another folder.";
    } else {
        r.message = "About " + format_bytes(need_work) + " (work) and " + format_bytes(need_install) +
                    " (install) will be used; enough space is free.";
    }
    return r;
}

}  // namespace fo2
