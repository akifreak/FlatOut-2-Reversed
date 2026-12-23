//! Finding the game: Steam, GOG, Heroic, Lutris, Wine prefixes, the Windows registry behind a trait; and the
//! prerequisites check of `--self-check`. Owner: L1a. Port of `launcher/src/detect.cpp`.
//!
//! Candidates only fill a list: a folder that exists and holds `FlatOut2.exe`. `fo2build.py --check-game` is the
//! judge of the version and the files; nothing here reads anything else from a candidate, and nothing is sent anywhere.

use std::collections::HashSet;
use std::fs;
use std::path::{Path, PathBuf};

use crate::paths::{system_env, to_utf8, weakly_canonical};
use crate::vdf::{steam_install_dir, steam_library_paths, STEAM_APP_ID, STEAM_DEFAULT_INSTALL_DIR};

/// A library list is a few KB; a huge file is not read.
const MAX_VDF_BYTES: u64 = 4 << 20;
/// Entries looked at per folder listing.
const MAX_ENTRIES: usize = 512;

// --- The Windows registry behind an interface -------------------------------------------------------------------

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum Hive {
    CurrentUser,
    LocalMachine,
}

pub trait Registry {
    /// A string value (REG_SZ/REG_EXPAND_SZ). Keys are `Software\Valve\Steam` style, 64-bit view.
    fn read_string(&self, hive: Hive, key: &str, value: &str) -> Option<String>;
    fn subkeys(&self, hive: Hive, key: &str) -> Vec<String>;
}

/// A registry that holds nothing (every platform but Windows).
pub struct EmptyRegistry;

impl Registry for EmptyRegistry {
    fn read_string(&self, _: Hive, _: &str, _: &str) -> Option<String> {
        None
    }
    fn subkeys(&self, _: Hive, _: &str) -> Vec<String> {
        Vec::new()
    }
}

/// The real registry on Windows; elsewhere one that holds nothing.
pub fn make_system_registry() -> Box<dyn Registry> {
    #[cfg(windows)]
    {
        Box::new(winreg::WindowsRegistry)
    }
    #[cfg(not(windows))]
    {
        Box::new(EmptyRegistry)
    }
}

#[cfg(windows)]
mod winreg {
    //! Real registry through the Win32 API declared by hand (std links advapi32 anyway): no extra crate.
    use super::{Hive, Registry, MAX_ENTRIES};
    use std::ffi::OsString;
    use std::os::windows::ffi::{OsStrExt, OsStringExt};

    type Hkey = isize;
    const HKEY_CURRENT_USER: Hkey = 0x8000_0001u32 as i32 as isize;
    const HKEY_LOCAL_MACHINE: Hkey = 0x8000_0002u32 as i32 as isize;
    const KEY_READ: u32 = 0x0002_0019;
    const KEY_WOW64_64KEY: u32 = 0x0100;
    const REG_SZ: u32 = 1;
    const REG_EXPAND_SZ: u32 = 2;
    const ERROR_SUCCESS: i32 = 0;

    #[link(name = "advapi32")]
    extern "system" {
        fn RegOpenKeyExW(
            key: Hkey,
            sub_key: *const u16,
            options: u32,
            sam: u32,
            result: *mut Hkey,
        ) -> i32;
        fn RegQueryValueExW(
            key: Hkey,
            value_name: *const u16,
            reserved: *mut u32,
            kind: *mut u32,
            data: *mut u8,
            data_len: *mut u32,
        ) -> i32;
        fn RegEnumKeyExW(
            key: Hkey,
            index: u32,
            name: *mut u16,
            name_len: *mut u32,
            reserved: *mut u32,
            class: *mut u16,
            class_len: *mut u32,
            last_write: *mut u64,
        ) -> i32;
        fn RegCloseKey(key: Hkey) -> i32;
    }

    fn wide(text: &str) -> Vec<u16> {
        std::ffi::OsStr::new(text)
            .encode_wide()
            .chain(Some(0))
            .collect()
    }

    fn root(hive: Hive) -> Hkey {
        match hive {
            Hive::CurrentUser => HKEY_CURRENT_USER,
            Hive::LocalMachine => HKEY_LOCAL_MACHINE,
        }
    }

    fn open(hive: Hive, key: &str) -> Option<Hkey> {
        let mut handle: Hkey = 0;
        let name = wide(key);
        // SAFETY: `name` is NUL-terminated and outlives the call; `handle` is a valid out location.
        let status = unsafe {
            RegOpenKeyExW(
                root(hive),
                name.as_ptr(),
                0,
                KEY_READ | KEY_WOW64_64KEY,
                &mut handle,
            )
        };
        (status == ERROR_SUCCESS).then_some(handle)
    }

    pub struct WindowsRegistry;

    impl Registry for WindowsRegistry {
        fn read_string(&self, hive: Hive, key: &str, value: &str) -> Option<String> {
            let handle = open(hive, key)?;
            let name = wide(value);
            let mut kind = 0u32;
            let mut bytes = 0u32;
            let mut result = None;
            // SAFETY: all pointers are valid for the sizes passed; the buffer is sized by the first call.
            unsafe {
                if RegQueryValueExW(
                    handle,
                    name.as_ptr(),
                    std::ptr::null_mut(),
                    &mut kind,
                    std::ptr::null_mut(),
                    &mut bytes,
                ) == ERROR_SUCCESS
                    && (kind == REG_SZ || kind == REG_EXPAND_SZ)
                    && bytes > 0
                    && bytes < (1 << 20)
                {
                    let mut buffer = vec![0u16; bytes as usize / 2 + 1];
                    let mut size = bytes;
                    if RegQueryValueExW(
                        handle,
                        name.as_ptr(),
                        std::ptr::null_mut(),
                        &mut kind,
                        buffer.as_mut_ptr() as *mut u8,
                        &mut size,
                    ) == ERROR_SUCCESS
                    {
                        buffer.truncate(size as usize / 2);
                        while buffer.last() == Some(&0) {
                            buffer.pop();
                        }
                        let text = OsString::from_wide(&buffer).to_string_lossy().into_owned();
                        if !text.is_empty() {
                            result = Some(text);
                        }
                    }
                }
                RegCloseKey(handle);
            }
            result
        }

        fn subkeys(&self, hive: Hive, key: &str) -> Vec<String> {
            let mut names = Vec::new();
            let Some(handle) = open(hive, key) else {
                return names;
            };
            let mut index = 0u32;
            while names.len() < MAX_ENTRIES {
                let mut buffer = [0u16; 256];
                let mut length = 256u32;
                // SAFETY: `buffer` holds `length` u16; the unused outputs are null.
                let status = unsafe {
                    RegEnumKeyExW(
                        handle,
                        index,
                        buffer.as_mut_ptr(),
                        &mut length,
                        std::ptr::null_mut(),
                        std::ptr::null_mut(),
                        std::ptr::null_mut(),
                        std::ptr::null_mut(),
                    )
                };
                if status != ERROR_SUCCESS {
                    break;
                }
                names.push(
                    OsString::from_wide(&buffer[..length as usize])
                        .to_string_lossy()
                        .into_owned(),
                );
                index += 1;
            }
            // SAFETY: `handle` was opened above and is closed once.
            unsafe { RegCloseKey(handle) };
            names
        }
    }
}

// --- Detection --------------------------------------------------------------------------------------------------

#[derive(Debug, Clone, PartialEq, Eq)]
pub struct Candidate {
    /// The game folder (holds `FlatOut2.exe`).
    pub path: String,
    /// "Steam", "GOG", "Heroic", "Lutris", "Wine (GOG Galaxy)": shown next to the path.
    pub source: String,
}

#[derive(Default)]
pub struct DetectEnv<'a> {
    /// Linux: the user's home; Windows: the user profile.
    pub home: String,
    /// May be empty: `<home>/.local/share`.
    pub xdg_data_home: String,
    /// Use the registry and Program Files instead of the Linux roots.
    pub windows: bool,
    pub registry: Option<&'a dyn Registry>,
    /// "Program Files (x86)" and friends, checked after the registry.
    pub windows_program_dirs: Vec<String>,
}

/// HOME / XDG_DATA_HOME / ProgramFiles(x86) of this process, for the platform it runs on.
pub fn system_detect_env(registry: Option<&dyn Registry>) -> DetectEnv<'_> {
    let get = |name: &str| system_env(name).unwrap_or_default();
    let mut env = DetectEnv {
        home: get("HOME"),
        xdg_data_home: get("XDG_DATA_HOME"),
        registry,
        ..DetectEnv::default()
    };
    if env.home.is_empty() {
        env.home = get("USERPROFILE");
    }
    if cfg!(windows) {
        env.windows = true;
        for name in ["ProgramFiles(x86)", "ProgramFiles", "ProgramW6432"] {
            let dir = get(name);
            if !dir.is_empty() && !env.windows_program_dirs.contains(&dir) {
                env.windows_program_dirs.push(dir);
            }
        }
    }
    env
}

/// A folder that exists and holds `FlatOut2.exe` (the cheap test candidates must pass).
pub fn has_flatout2_exe(folder: &str) -> bool {
    if folder.is_empty() {
        return false;
    }
    let dir = Path::new(folder);
    dir.is_dir() && dir.join("FlatOut2.exe").is_file()
}

fn read_file(path: &Path) -> Vec<u8> {
    match fs::metadata(path) {
        Ok(m) if m.is_file() && m.len() <= MAX_VDF_BYTES => fs::read(path).unwrap_or_default(),
        _ => Vec::new(),
    }
}

fn subdirs(dir: &Path) -> Vec<PathBuf> {
    let Ok(entries) = fs::read_dir(dir) else {
        return Vec::new();
    };
    let mut out: Vec<PathBuf> = entries
        .filter_map(Result::ok)
        .map(|e| e.path())
        .filter(|p| p.is_dir())
        .take(MAX_ENTRIES * 8)
        .collect();
    out.sort();
    out.truncate(MAX_ENTRIES);
    out
}

#[derive(Default)]
struct Collector {
    found: Vec<Candidate>,
    seen: HashSet<String>,
}

impl Collector {
    fn add(&mut self, folder: &Path, source: &str) {
        let text = to_utf8(folder);
        if !has_flatout2_exe(&text) {
            return;
        }
        let mut key = to_utf8(&weakly_canonical(folder));
        if cfg!(windows) {
            key = key.to_lowercase();
        }
        if !self.seen.insert(key) {
            return;
        }
        self.found.push(Candidate {
            path: text,
            source: source.to_string(),
        });
    }

    /// `<root>/<name>/FlatOut2.exe` and `<root>/<name>/game/FlatOut2.exe`
    fn scan_install_root(&mut self, root: &Path, source: &str) {
        for dir in subdirs(root) {
            self.add(&dir, source);
            self.add(&dir.join("game"), source);
        }
    }

    fn steam_libraries(&mut self, steam_root: &Path) {
        let mut libraries = vec![steam_root.to_path_buf()];
        let mut text = read_file(&steam_root.join("steamapps").join("libraryfolders.vdf"));
        if text.is_empty() {
            text = read_file(&steam_root.join("config").join("libraryfolders.vdf"));
            // older clients
        }
        libraries.extend(steam_library_paths(&text).into_iter().map(PathBuf::from));
        for library in libraries {
            let apps = library.join("steamapps");
            let manifest = read_file(&apps.join(format!("appmanifest_{STEAM_APP_ID}.acf")));
            let mut install = steam_install_dir(&manifest);
            // installdir comes from a file we do not control: one plain folder name, nothing that leaves common/
            if install.is_empty()
                || install.contains('/')
                || install.contains('\\')
                || install == "."
                || install == ".."
            {
                install = STEAM_DEFAULT_INSTALL_DIR.to_string();
            }
            self.add(&apps.join("common").join(install), "Steam");
        }
    }
}

/// Candidates in a fixed order (Steam, GOG, Heroic, Lutris, Wine prefixes), each folder once.
pub fn detect_games(env: &DetectEnv) -> Vec<Candidate> {
    let mut out = Collector::default();
    let home = PathBuf::from(&env.home);

    if env.windows {
        let mut steam_roots: Vec<PathBuf> = Vec::new();
        if let Some(reg) = env.registry {
            if let Some(v) =
                reg.read_string(Hive::CurrentUser, "Software\\Valve\\Steam", "SteamPath")
            {
                steam_roots.push(PathBuf::from(v));
            }
            if let Some(v) = reg.read_string(
                Hive::LocalMachine,
                "SOFTWARE\\WOW6432Node\\Valve\\Steam",
                "InstallPath",
            ) {
                steam_roots.push(PathBuf::from(v));
            }
        }
        for dir in &env.windows_program_dirs {
            steam_roots.push(Path::new(dir).join("Steam"));
        }
        for root in &steam_roots {
            out.steam_libraries(root);
        }

        // GOG lists more than one id per edition: every subkey is looked at, none is hard-coded.
        if let Some(reg) = env.registry {
            let games = "SOFTWARE\\WOW6432Node\\GOG.com\\Games";
            for id in reg.subkeys(Hive::LocalMachine, games) {
                if let Some(v) =
                    reg.read_string(Hive::LocalMachine, &format!("{games}\\{id}"), "path")
                {
                    out.add(Path::new(&v), "GOG");
                }
            }
        }
        for dir in &env.windows_program_dirs {
            out.scan_install_root(&Path::new(dir).join("GOG Galaxy").join("Games"), "GOG");
        }
        return out.found;
    }

    if env.home.is_empty() {
        return out.found;
    }
    let data = if env.xdg_data_home.is_empty() {
        home.join(".local").join("share")
    } else {
        PathBuf::from(&env.xdg_data_home)
    };
    for root in [
        home.join(".steam").join("steam"),
        home.join(".steam").join("root"),
        data.join("Steam"),
        home.join(".var/app/com.valvesoftware.Steam/.local/share/Steam"),
    ] {
        out.steam_libraries(&root);
    }

    out.scan_install_root(&home.join("GOG Games"), "GOG");
    out.scan_install_root(&home.join("Games").join("Heroic"), "Heroic");
    out.scan_install_root(&home.join("Games"), "Lutris");

    // Wine prefixes: ~/.wine, Lutris prefixes (~/Games/<name>), Heroic's (~/Games/Heroic/Prefixes/<...>/<name>)
    let mut prefixes = vec![home.join(".wine")];
    prefixes.extend(subdirs(&home.join("Games")));
    for dir in subdirs(&home.join("Games").join("Heroic").join("Prefixes")) {
        prefixes.push(dir.clone());
        prefixes.extend(subdirs(&dir));
    }
    for prefix in &prefixes {
        out.scan_install_root(&prefix.join("drive_c").join("GOG Games"), "Wine (GOG)");
        out.scan_install_root(
            &prefix.join("drive_c/Program Files (x86)/GOG Galaxy/Games"),
            "Wine (GOG Galaxy)",
        );
        out.add(
            &prefix
                .join("drive_c/Program Files (x86)/Steam/steamapps/common")
                .join(STEAM_DEFAULT_INSTALL_DIR),
            "Wine (Steam)",
        );
    }
    out.found
}

// --- Prerequisites (--self-check) -------------------------------------------------------------------------------

/// The oldest Python the builder runs on (`fo2build.py` uses `Path.unlink(missing_ok=True)`, new in 3.8).
pub const MIN_PYTHON: (u32, u32) = (3, 8);

/// What a command did: its exit code (`None` if killed) and standard output.
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct RunOutput {
    pub code: Option<i32>,
    pub stdout: String,
}

/// The system as the prerequisites check sees it; tests replace it.
pub trait SystemProbe {
    /// Runs `program args...`; `None` if it cannot be started.
    fn run(&self, program: &str, args: &[&str]) -> Option<RunOutput>;
    /// Whether an executable of this name is on `PATH`.
    fn on_path(&self, program: &str) -> bool;
    /// Whether the shared library (`libvulkan.so.1`) can be found by the loader's usual places.
    fn has_library(&self, soname: &str) -> bool;
}

/// The running system.
pub struct RealSystem;

impl SystemProbe for RealSystem {
    fn run(&self, program: &str, args: &[&str]) -> Option<RunOutput> {
        let out = std::process::Command::new(program)
            .args(args)
            .stdin(std::process::Stdio::null())
            .output()
            .ok()?;
        Some(RunOutput {
            code: out.status.code(),
            stdout: String::from_utf8_lossy(&out.stdout).into_owned(),
        })
    }

    fn on_path(&self, program: &str) -> bool {
        let Some(path) = std::env::var_os("PATH") else {
            return false;
        };
        std::env::split_paths(&path).any(|dir| is_executable(&dir.join(program)))
    }

    fn has_library(&self, soname: &str) -> bool {
        if let Some(out) = self.run("ldconfig", &["-p"]) {
            if ldconfig_lists(&out.stdout, soname) {
                return true;
            }
        }
        let mut dirs: Vec<PathBuf> = std::env::var_os("LD_LIBRARY_PATH")
            .map(|v| std::env::split_paths(&v).collect())
            .unwrap_or_default();
        dirs.extend(
            [
                "/usr/lib",
                "/usr/lib64",
                "/usr/lib/x86_64-linux-gnu",
                "/lib",
                "/lib64",
                "/lib/x86_64-linux-gnu",
                "/usr/local/lib",
                "/usr/local/lib64",
            ]
            .map(PathBuf::from),
        );
        library_in_dirs(soname, &dirs)
    }
}

fn is_executable(path: &Path) -> bool {
    #[cfg(unix)]
    {
        use std::os::unix::fs::PermissionsExt;
        fs::metadata(path)
            .map(|m| m.is_file() && m.permissions().mode() & 0o111 != 0)
            .unwrap_or(false)
    }
    #[cfg(not(unix))]
    {
        path.is_file()
    }
}

/// Whether `ldconfig -p` output lists the library: a line `\tlibvulkan.so.1 (libc6,x86-64) => /path`.
pub fn ldconfig_lists(output: &str, soname: &str) -> bool {
    output
        .lines()
        .any(|line| line.split_whitespace().next() == Some(soname))
}

/// Whether one of `dirs` holds a file called `soname`.
pub fn library_in_dirs(soname: &str, dirs: &[PathBuf]) -> bool {
    dirs.iter().any(|dir| dir.join(soname).exists())
}

/// "3.12" style output of `sys.version_info` as `(major, minor)`.
fn parse_version(text: &str) -> Option<(u32, u32)> {
    let mut parts = text.split_whitespace();
    Some((parts.next()?.parse().ok()?, parts.next()?.parse().ok()?))
}

/// One plain sentence per missing prerequisite of the build; empty when everything is there. `interpreter` is the
/// same path that is handed to the runner (system `python3`, or the one the settings name), so the check and the
/// build cannot differ. Windows: nothing beyond the kit's own Python, so nothing to check here.
pub fn check_prerequisites(
    interpreter: &str,
    windows: bool,
    system: &dyn SystemProbe,
) -> Vec<String> {
    let mut missing = Vec::new();
    if windows {
        return missing;
    }
    let (min_major, min_minor) = MIN_PYTHON;
    let version = system
        .run(
            interpreter,
            &[
                "-I",
                "-c",
                "import sys; print(sys.version_info[0], sys.version_info[1])",
            ],
        )
        .filter(|o| o.code == Some(0))
        .and_then(|o| parse_version(&o.stdout));
    match version {
        None => missing.push(format!(
            "Python ({interpreter}) was not found or does not run: install python3 (version {min_major}.{min_minor} or newer)."
        )),
        Some(found) if found < MIN_PYTHON => missing.push(format!(
            "Python {}.{} ({interpreter}) is too old: install python3 version {min_major}.{min_minor} or newer.",
            found.0, found.1
        )),
        Some(_) => {
            let imports_ok = |code: &str| {
                system
                    .run(interpreter, &["-I", "-c", code])
                    .is_some_and(|o| o.code == Some(0))
            };
            if !imports_ok("import capstone, pefile") {
                let lacking: Vec<&str> = [("capstone", "python3-capstone"), ("pefile", "python3-pefile")]
                    .into_iter()
                    .filter(|(module, _)| !imports_ok(&format!("import {module}")))
                    .map(|(_, package)| package)
                    .collect();
                missing.push(if lacking.is_empty() {
                    format!("Python ({interpreter}) cannot import capstone and pefile: install python3-capstone and python3-pefile.")
                } else {
                    format!(
                        "Python ({interpreter}) is missing modules: install {} (or pip install capstone pefile).",
                        lacking.join(" and ")
                    )
                });
            }
        }
    }
    for compiler in ["clang", "clang++"] {
        if !system.on_path(compiler) {
            missing.push(format!(
                "{compiler} was not found: install the clang package."
            ));
        }
    }
    if !system.has_library("libvulkan.so.1") {
        missing.push(
            "The Vulkan loader (libvulkan.so.1) was not found: install your distribution's vulkan loader package (vulkan-icd-loader, libvulkan1 or similar)."
                .to_string(),
        );
    }
    missing
}
