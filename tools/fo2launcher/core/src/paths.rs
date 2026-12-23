//! The per-user data directories, settings, the builder's command line pieces and the stop file.
//! Owner: L1a. Port of `launcher/src/paths.cpp` (the SDL parts are std here).
//!
//! Environment access goes through an [`EnvFn`] so tests run against a fake home. Paths cross the API as UTF-8
//! strings with `/` separators (what the C++ launcher's `generic_u8string` produced).

use std::fs;
use std::io::Write;
use std::path::{Component, Path, PathBuf};
use std::time::{SystemTime, UNIX_EPOCH};

/// Name of the per-user folder below the platform's base directories.
pub const APP_DIR: &str = "fo2recomp";

/// Looks an environment variable up (`None` or empty: not set).
pub type EnvFn<'a> = &'a dyn Fn(&str) -> Option<String>;

/// The process's real environment.
pub fn system_env(name: &str) -> Option<String> {
    std::env::var_os(name).map(|v| v.to_string_lossy().into_owned())
}

fn get(env: EnvFn, name: &str) -> String {
    env(name).unwrap_or_default()
}

/// `/`-separated UTF-8 text of a path.
pub fn to_utf8(path: &Path) -> String {
    let text = path.to_string_lossy();
    if cfg!(windows) {
        text.replace('\\', "/")
    } else {
        text.into_owned()
    }
}

#[derive(Debug, Clone, Default, PartialEq, Eq)]
pub struct Settings {
    /// The player's FlatOut 2 folder.
    pub game: String,
    pub work: String,
    pub out: String,
    /// `fo2build.py`.
    pub builder: String,
    /// `python3` (Linux) / `<kit>/tools/python/python.exe` (Windows).
    pub interpreter: String,
    /// 0: builder default.
    pub jobs: u32,
    /// `--stop-file` for this one run (never saved): see [`new_stop_file`].
    pub stop_file: String,
}

/// The three per-user roots: settings and log, kits/work/install, downloads.
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct Dirs {
    pub config: String,
    pub data: String,
    pub cache: String,
}

impl Dirs {
    /// Linux: XDG (`~/.config`, `~/.local/share`, `~/.cache` below `fo2recomp/`). Windows: `%APPDATA%` for the
    /// config, `%LOCALAPPDATA%` for data and downloads. `windows` selects the layout, so both can be tested anywhere.
    pub fn from_env(env: EnvFn, windows: bool) -> Dirs {
        let home = {
            let h = get(env, "HOME");
            if h.is_empty() {
                get(env, "USERPROFILE")
            } else {
                h
            }
        };
        let join = |base: String| to_utf8(&Path::new(&base).join(APP_DIR));
        if windows {
            let appdata = Some(get(env, "APPDATA"))
                .filter(|s| !s.is_empty())
                .unwrap_or(home.clone());
            let local = Some(get(env, "LOCALAPPDATA"))
                .filter(|s| !s.is_empty())
                .unwrap_or(home);
            Dirs {
                config: join(appdata),
                data: join(local.clone()),
                cache: to_utf8(&Path::new(&local).join(APP_DIR).join("cache")),
            }
        } else {
            let xdg = |name: &str, fallback: &str| {
                let v = get(env, name);
                if v.is_empty() {
                    format!("{home}/{fallback}")
                } else {
                    v
                }
            };
            Dirs {
                config: join(xdg("XDG_CONFIG_HOME", ".config")),
                data: join(xdg("XDG_DATA_HOME", ".local/share")),
                cache: join(xdg("XDG_CACHE_HOME", ".cache")),
            }
        }
    }

    /// The real directories of this process on this platform.
    pub fn system() -> Dirs {
        Dirs::from_env(&system_env, cfg!(windows))
    }

    /// `--data-dir <dir>`: everything under one root (`config/`, `data/`, `cache/`), for tests and the gate.
    pub fn under_root(root: &str) -> Dirs {
        let root = Path::new(root);
        Dirs {
            config: to_utf8(&root.join("config")),
            data: to_utf8(&root.join("data")),
            cache: to_utf8(&root.join("cache")),
        }
    }

    pub fn settings_file(&self) -> String {
        to_utf8(&Path::new(&self.config).join("settings.txt"))
    }
    pub fn kits_dir(&self) -> String {
        to_utf8(&Path::new(&self.data).join("kits"))
    }
    pub fn work_dir(&self) -> String {
        to_utf8(&Path::new(&self.data).join("work"))
    }
    pub fn install_dir(&self) -> String {
        to_utf8(&Path::new(&self.data).join("install"))
    }
    pub fn downloads_dir(&self) -> String {
        to_utf8(&Path::new(&self.cache).join("downloads"))
    }
}

/// `<config>/fo2recomp` of this process.
pub fn config_dir() -> String {
    Dirs::system().config
}

/// `<data>/fo2recomp` of this process.
pub fn data_dir() -> String {
    Dirs::system().data
}

/// `fo2build.py` as `<dir>/tools/release/fo2build.py`, looked for from `start` and up to four levels above it.
/// `start` is the executable's folder in the app. Empty if not found.
pub fn find_builder(start: &str) -> String {
    let mut dir = PathBuf::from(start);
    for _ in 0..5 {
        if dir.as_os_str().is_empty() {
            break;
        }
        let candidate = dir.join("tools").join("release").join("fo2build.py");
        if candidate.is_file() {
            return to_utf8(&candidate);
        }
        match dir.parent() {
            Some(parent) if parent != dir => dir = parent.to_path_buf(),
            _ => break,
        }
    }
    String::new()
}

/// [`find_builder`] from the running executable's folder.
pub fn find_builder_near_exe() -> String {
    std::env::current_exe()
        .ok()
        .and_then(|exe| exe.parent().map(|p| find_builder(&to_utf8(p))))
        .unwrap_or_default()
}

fn normalize(path: &Path) -> PathBuf {
    let mut out = PathBuf::new();
    for component in path.components() {
        match component {
            Component::CurDir => {}
            Component::ParentDir => {
                if !out.pop() {
                    out.push("..");
                }
            }
            other => out.push(other.as_os_str()),
        }
    }
    out
}

/// The kit root a builder path implies (`<kit>/tools/release/fo2build.py`), else empty.
pub fn kit_of_builder(builder: &str) -> String {
    if builder.is_empty() {
        return String::new();
    }
    let p = normalize(Path::new(builder));
    let name = |p: &Path| p.file_name().map(|n| n.to_string_lossy().into_owned());
    if name(&p).as_deref() != Some("fo2build.py") {
        return String::new();
    }
    let Some(release) = p.parent() else {
        return String::new();
    };
    let tools = release.parent();
    if name(release).as_deref() != Some("release")
        || tools.and_then(name).as_deref() != Some("tools")
    {
        return String::new();
    }
    tools
        .and_then(|t| t.parent())
        .map(to_utf8)
        .unwrap_or_default()
}

/// Platform default of the interpreter: `python3`, or the kit's `python/python.exe` on Windows (falls back to
/// `python`).
pub fn default_interpreter(builder: &str, windows: bool) -> String {
    if windows {
        let kit = kit_of_builder(builder);
        if !kit.is_empty() {
            for rel in ["tools/python/python.exe", "python/python.exe"] {
                let candidate = Path::new(&kit).join(rel);
                if candidate.is_file() {
                    return to_utf8(&candidate);
                }
            }
        }
        "python".to_string()
    } else {
        "python3".to_string()
    }
}

/// Settings with defaults filled in; `builder_hint` is a `--builder` argument (empty: look near the executable).
pub fn default_settings(dirs: &Dirs, builder_hint: &str) -> Settings {
    let builder = if builder_hint.is_empty() {
        find_builder_near_exe()
    } else {
        builder_hint.to_string()
    };
    Settings {
        interpreter: default_interpreter(&builder, cfg!(windows)),
        builder,
        work: dirs.work_dir(),
        out: dirs.install_dir(),
        ..Settings::default()
    }
}

/// Reads `settings.txt` into `settings`; a missing file, line or empty value keeps what is there.
pub fn load_settings(dirs: &Dirs, settings: &mut Settings) {
    let Ok(bytes) = fs::read(dirs.settings_file()) else {
        return;
    };
    let text = String::from_utf8_lossy(&bytes);
    for line in text.lines() {
        let line = line.strip_suffix('\r').unwrap_or(line);
        let Some((key, value)) = line.split_once('=') else {
            continue;
        };
        if value.is_empty() {
            continue;
        }
        match key {
            "game" => settings.game = value.to_string(),
            "work" => settings.work = value.to_string(),
            "out" => settings.out = value.to_string(),
            "builder" => settings.builder = value.to_string(),
            "interpreter" => settings.interpreter = value.to_string(),
            "jobs" => settings.jobs = atoi(value),
            _ => {}
        }
    }
}

/// Leading digits as a number, 0 for anything else (what `SDL_atoi` gave the C++ launcher; negative becomes 0).
fn atoi(value: &str) -> u32 {
    let digits: String = value.chars().take_while(|c| c.is_ascii_digit()).collect();
    digits.parse().unwrap_or(0)
}

/// Writes `settings.txt`; false if the folder or file cannot be written.
pub fn save_settings(dirs: &Dirs, settings: &Settings) -> bool {
    if fs::create_dir_all(&dirs.config).is_err() {
        return false;
    }
    let text = format!(
        "game={}\nwork={}\nout={}\nbuilder={}\ninterpreter={}\njobs={}\n",
        settings.game,
        settings.work,
        settings.out,
        settings.builder,
        settings.interpreter,
        settings.jobs
    );
    fs::File::create(dirs.settings_file())
        .and_then(|mut f| f.write_all(text.as_bytes()))
        .is_ok()
}

/// A path unique to one builder invocation, `<work>/state/stop-<pid>-<time>`. The folder is created, the file does
/// not exist yet; the builder watches for it and the launcher writes it on Cancel.
pub fn new_stop_file(work: &str) -> Result<String, String> {
    let dir = Path::new(work).join("state");
    if fs::create_dir_all(&dir).is_err() || !dir.is_dir() {
        return Err(format!(
            "Cannot create the folder {} for the stop file.",
            to_utf8(&dir)
        ));
    }
    let pid = std::process::id();
    let now = SystemTime::now()
        .duration_since(UNIX_EPOCH)
        .map(|d| d.as_millis())
        .unwrap_or(0);
    for attempt in 0..100u128 {
        let path = dir.join(format!("stop-{pid}-{}", now + attempt));
        if fs::symlink_metadata(&path).is_err() {
            return Ok(to_utf8(&path));
        }
    }
    Err(format!(
        "Cannot find a free name for the stop file in {}.",
        to_utf8(&dir)
    ))
}

/// argv for the child: interpreter, `-I`, builder, then the arguments. Never a shell string.
pub fn builder_argv(settings: &Settings, args: &[String]) -> Vec<String> {
    let mut argv = vec![
        settings.interpreter.clone(),
        "-I".to_string(),
        settings.builder.clone(),
    ];
    argv.extend(args.iter().cloned());
    argv
}

pub fn check_args(settings: &Settings) -> Vec<String> {
    vec![
        "--game".into(),
        settings.game.clone(),
        "--check-game".into(),
    ]
}

pub fn build_args(settings: &Settings) -> Vec<String> {
    let mut args: Vec<String> = vec![
        "--game".into(),
        settings.game.clone(),
        "--out".into(),
        settings.out.clone(),
        "--work".into(),
        settings.work.clone(),
    ];
    if settings.jobs > 0 {
        args.push("--jobs".into());
        args.push(settings.jobs.to_string());
    }
    if !settings.stop_file.is_empty() {
        args.push("--stop-file".into());
        args.push(settings.stop_file.clone());
    }
    args
}

/// The installed game as the launcher starts it: `fo2.x86_64` (Linux) or `FlatOut2.exe` (Windows).
pub fn game_exe_name() -> &'static str {
    if cfg!(windows) {
        "FlatOut2.exe"
    } else {
        "fo2.x86_64"
    }
}

pub fn game_exe_path(out: &str) -> String {
    to_utf8(&Path::new(out).join(game_exe_name()))
}

/// Starts the game detached: working directory `<out>`, no arguments, the launcher's environment. `exe_name`
/// replaces the platform's name (tests). A plain message if there is no such file or it cannot start.
pub fn launch_game(out: &str, exe_name: Option<&str>) -> Result<(), String> {
    let exe = Path::new(out).join(exe_name.unwrap_or(game_exe_name()));
    if out.is_empty() || !exe.is_file() {
        return Err(format!(
            "The game is not installed yet: {} does not exist.",
            to_utf8(&exe)
        ));
    }
    let mut child = std::process::Command::new(&exe)
        .current_dir(out)
        .spawn()
        .map_err(|e| format!("Cannot start the game: {e}"))?;
    // Reap it in the background so it never lingers as a zombie while the launcher runs.
    std::thread::spawn(move || {
        let _ = child.wait();
    });
    Ok(())
}

/// A game folder looks plausible: a directory containing `FlatOut2.exe` (the builder's check is the real one).
pub fn game_folder_plausible(game: &str) -> bool {
    if game.is_empty() {
        return false;
    }
    let dir = Path::new(game);
    dir.is_dir() && dir.join("FlatOut2.exe").is_file()
}

/// Canonical form of the longest existing prefix of `path`, plus the rest, lexically normalised
/// (`std::filesystem::weakly_canonical`).
pub fn weakly_canonical(path: &Path) -> PathBuf {
    let absolute = if path.is_absolute() {
        path.to_path_buf()
    } else {
        std::env::current_dir().unwrap_or_default().join(path)
    };
    let absolute = normalize(&absolute);
    let mut existing = absolute.as_path();
    let mut rest: Vec<&std::ffi::OsStr> = Vec::new();
    loop {
        if let Ok(canonical) = existing.canonicalize() {
            let mut out = canonical;
            for part in rest.iter().rev() {
                out.push(part);
            }
            return out;
        }
        match (existing.file_name(), existing.parent()) {
            (Some(name), Some(parent)) => {
                rest.push(name);
                existing = parent;
            }
            _ => return absolute,
        }
    }
}

/// Two paths overlap (equal, or one inside the other): the builder refuses these.
pub fn paths_overlap(a: &str, b: &str) -> bool {
    if a.is_empty() || b.is_empty() {
        return false;
    }
    let fold = |p: PathBuf| {
        if cfg!(windows) {
            PathBuf::from(p.to_string_lossy().to_lowercase())
        } else {
            p
        }
    };
    let pa = fold(weakly_canonical(Path::new(a)));
    let pb = fold(weakly_canonical(Path::new(b)));
    pa.starts_with(&pb) || pb.starts_with(&pa)
}
