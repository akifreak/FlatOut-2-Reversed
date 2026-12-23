//! Free-space check before a build. Owner: L1a. Port of `launcher/src/space.cpp`.
//!
//! Std only: the free bytes of a volume come from `df -Pk` on Linux (no libc crate) and from `GetDiskFreeSpaceExW`
//! on Windows; the volume id is the device number (Linux) or the drive/share (Windows).

use std::path::{Path, PathBuf};

pub const GIB: u64 = 1024 * 1024 * 1024;
/// PROVISIONAL peak size of the work folder, until the gate (`tools/release/gate.sh`) reports the real peak.
pub const PROVISIONAL_WORK_BYTES: u64 = 8 * GIB;
/// PROVISIONAL peak size of the install folder (the archive plus the executable and libraries). The game's own
/// folder is read, never written; a copy into `<out>/gamedata` would add its size (about 3.5 GB).
pub const PROVISIONAL_INSTALL_BYTES: u64 = 4 * GIB;

/// Where the numbers come from; tests replace it.
pub trait SpaceProbe {
    /// Bytes a normal user can still write below `path` (the nearest existing folder above it). `None` if unknown.
    fn free_bytes(&self, path: &str) -> Option<u64>;
    /// Names the drive/filesystem `path` lives on; equal ids mean the same free space. Empty if unknown.
    fn volume_id(&self, path: &str) -> String;
}

#[derive(Debug, Clone, Default, PartialEq, Eq)]
pub struct SpaceReport {
    /// False: the build should not start.
    pub ok: bool,
    /// False: the free space could not be read (`ok` stays true).
    pub checked: bool,
    pub same_volume: bool,
    pub need_work: u64,
    pub need_install: u64,
    pub free_work: u64,
    pub free_install: u64,
    /// Plain words; empty when there is nothing to say.
    pub message: String,
}

fn existing_ancestor(path: &str) -> Option<PathBuf> {
    let mut p = std::path::absolute(Path::new(path)).ok()?;
    while !p.exists() {
        let parent = p.parent()?.to_path_buf();
        p = parent;
    }
    Some(p)
}

/// The probe of the running system.
pub struct SystemProbe;

pub fn system_space_probe() -> &'static SystemProbe {
    static PROBE: SystemProbe = SystemProbe;
    &PROBE
}

impl SpaceProbe for SystemProbe {
    fn free_bytes(&self, path: &str) -> Option<u64> {
        let dir = existing_ancestor(path)?;
        system::free_bytes(&dir)
    }

    fn volume_id(&self, path: &str) -> String {
        match existing_ancestor(path) {
            Some(dir) => system::volume_id(&dir),
            None => String::new(),
        }
    }
}

#[cfg(unix)]
mod system {
    use std::os::unix::fs::MetadataExt;
    use std::path::Path;
    use std::process::Command;

    pub fn free_bytes(dir: &Path) -> Option<u64> {
        let out = Command::new("df")
            .arg("-Pk")
            .arg("--")
            .arg(dir)
            .env("LC_ALL", "C")
            .output()
            .ok()?;
        if !out.status.success() {
            return None;
        }
        super::parse_df(&String::from_utf8_lossy(&out.stdout))
    }

    pub fn volume_id(dir: &Path) -> String {
        std::fs::metadata(dir)
            .map(|m| m.dev().to_string())
            .unwrap_or_default()
    }
}

#[cfg(windows)]
mod system {
    use std::os::windows::ffi::OsStrExt;
    use std::path::{Component, Path};

    #[link(name = "kernel32")]
    extern "system" {
        fn GetDiskFreeSpaceExW(
            directory: *const u16,
            available_to_caller: *mut u64,
            total: *mut u64,
            total_free: *mut u64,
        ) -> i32;
    }

    pub fn free_bytes(dir: &Path) -> Option<u64> {
        let wide: Vec<u16> = dir.as_os_str().encode_wide().chain(Some(0)).collect();
        let (mut available, mut total, mut free) = (0u64, 0u64, 0u64);
        // SAFETY: `wide` is NUL-terminated and outlives the call; the three outputs are valid u64 locations.
        let ok =
            unsafe { GetDiskFreeSpaceExW(wide.as_ptr(), &mut available, &mut total, &mut free) };
        (ok != 0).then_some(available)
    }

    /// The drive letter or UNC share. A mounted folder on another volume is not noticed (it counts as the same
    /// drive, which only makes the check stricter).
    pub fn volume_id(dir: &Path) -> String {
        match dir.components().next() {
            Some(Component::Prefix(prefix)) => prefix.as_os_str().to_string_lossy().to_lowercase(),
            _ => String::new(),
        }
    }
}

#[cfg(not(any(unix, windows)))]
mod system {
    use std::path::Path;
    pub fn free_bytes(_dir: &Path) -> Option<u64> {
        None
    }
    pub fn volume_id(_dir: &Path) -> String {
        String::new()
    }
}

/// The "Available" column (1 KiB blocks) of the data line of `df -Pk`.
#[cfg_attr(not(unix), allow(dead_code))]
fn parse_df(text: &str) -> Option<u64> {
    let line = text.lines().nth(1)?;
    // The filesystem name may hold spaces; the last five fields are numeric/mount columns, but the mount point may
    // hold spaces too. Take the first run of fields (from the left) that parses as: size used available capacity%.
    let fields: Vec<&str> = line.split_whitespace().collect();
    for start in 0..fields.len().saturating_sub(4) {
        let nums: Option<Vec<u64>> = fields[start..start + 3]
            .iter()
            .map(|f| f.parse().ok())
            .collect();
        if let (Some(n), true) = (nums, fields[start + 3].ends_with('%')) {
            return n[2].checked_mul(1024);
        }
    }
    None
}

/// "8.6 GB", "640 MB" (decimal units, one decimal for GB).
pub fn format_bytes(bytes: u64) -> String {
    if bytes >= 1_000_000_000 {
        format!("{:.1} GB", bytes as f64 / 1e9)
    } else {
        format!("{} MB", bytes / 1_000_000)
    }
}

fn need_text(what: &str, path: &str, need: u64, have: u64) -> String {
    format!(
        "Not enough free space for the {what} ({path}): about {} needed, {} free.",
        format_bytes(need),
        format_bytes(have)
    )
}

/// Both folders on one volume: their needs are added and compared with its free space once. Otherwise each is
/// compared on its own. Folders that do not exist yet are measured at their nearest existing parent.
pub fn check_free_space(
    work: &str,
    install: &str,
    need_work: u64,
    need_install: u64,
    probe: &dyn SpaceProbe,
) -> SpaceReport {
    let mut r = SpaceReport {
        ok: true,
        checked: true,
        need_work,
        need_install,
        ..SpaceReport::default()
    };
    let free_work = probe.free_bytes(work);
    let free_install = probe.free_bytes(install);
    let (Some(fw), Some(fi)) = (free_work, free_install) else {
        r.checked = false;
        r.message = format!(
            "Cannot read the free space of {}; make sure about {} are free.",
            if free_work.is_some() { install } else { work },
            format_bytes(need_work.saturating_add(need_install))
        );
        return r;
    };
    r.free_work = fw;
    r.free_install = fi;
    let work_id = probe.volume_id(work);
    let install_id = probe.volume_id(install);
    // Unknown ids count as one volume: adding the two needs can only make the check stricter.
    r.same_volume = work_id.is_empty() || install_id.is_empty() || work_id == install_id;
    if r.same_volume {
        let need = need_work.saturating_add(need_install);
        let have = fw.min(fi);
        if need > have {
            r.ok = false;
            r.message = format!(
                "Not enough free space: the work folder ({work}) and the install folder ({install}) are on the same drive and need about {} together, but only {} is free. Free up about {} or choose a folder on another drive.",
                format_bytes(need),
                format_bytes(have),
                format_bytes(need - have)
            );
        } else {
            r.message = format!(
                "About {} of {} free space will be used.",
                format_bytes(need),
                format_bytes(have)
            );
        }
        return r;
    }
    let mut problems = String::new();
    if need_work > fw {
        problems += &need_text("work folder", work, need_work, fw);
    }
    if need_install > fi {
        if !problems.is_empty() {
            problems += "\n";
        }
        problems += &need_text("install folder", install, need_install, fi);
    }
    if problems.is_empty() {
        r.message = format!(
            "About {} (work) and {} (install) will be used; enough space is free.",
            format_bytes(need_work),
            format_bytes(need_install)
        );
    } else {
        r.ok = false;
        r.message = format!("{problems} Free up space or choose another folder.");
    }
    r
}
