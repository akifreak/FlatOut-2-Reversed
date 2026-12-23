//! The `--self-check` prerequisites (new in the Rust launcher; no C++ twin). A fake system answers the probes.
mod common_detect;
use fo2launcher_core::detect::*;

struct Fake {
    python: Option<&'static str>, // "3 12" or None: cannot start
    modules: Vec<&'static str>,
    tools: Vec<&'static str>,
    vulkan: bool,
}

impl SystemProbe for Fake {
    fn run(&self, program: &str, args: &[&str]) -> Option<RunOutput> {
        assert_eq!(program, "python3");
        assert_eq!(args[0], "-I"); // isolated, like the builder
        let version = self.python?;
        let code = args[2];
        if code.starts_with("import sys") {
            return Some(RunOutput {
                code: Some(0),
                stdout: format!("{version}\n"),
            });
        }
        let wanted: Vec<&str> = code.trim_start_matches("import ").split(", ").collect();
        let ok = wanted.iter().all(|m| self.modules.contains(m));
        Some(RunOutput {
            code: Some(if ok { 0 } else { 1 }),
            stdout: String::new(),
        })
    }
    fn on_path(&self, program: &str) -> bool {
        self.tools.contains(&program)
    }
    fn has_library(&self, soname: &str) -> bool {
        assert_eq!(soname, "libvulkan.so.1");
        self.vulkan
    }
}

fn all_there() -> Fake {
    Fake {
        python: Some("3 12"),
        modules: vec!["capstone", "pefile"],
        tools: vec!["clang", "clang++"],
        vulkan: true,
    }
}

#[test]
fn prereq_everything_present() {
    assert!(check_prerequisites("python3", false, &all_there()).is_empty());
}

#[test]
fn prereq_windows_needs_nothing_beyond_the_kit() {
    let nothing = Fake {
        python: None,
        modules: vec![],
        tools: vec![],
        vulkan: false,
    };
    assert!(check_prerequisites("python3", true, &nothing).is_empty());
}

#[test]
fn prereq_each_missing_item_is_one_sentence() {
    let nothing = Fake {
        python: None,
        modules: vec![],
        tools: vec![],
        vulkan: false,
    };
    let m = check_prerequisites("python3", false, &nothing);
    assert_eq!(m.len(), 4, "{m:#?}"); // python, clang, clang++, vulkan
    assert!(
        m[0].contains("install python3")
            && m[1].starts_with("clang was")
            && m[2].starts_with("clang++ was")
    );
    assert!(m[3].contains("libvulkan.so.1"));
    for s in &m {
        assert!(s.ends_with('.') && !s.contains('\n'));
    }
}

#[test]
fn prereq_old_python_and_missing_modules() {
    let old = Fake {
        python: Some("3 6"),
        ..all_there()
    };
    let m = check_prerequisites("python3", false, &old);
    assert_eq!(m.len(), 1);
    assert!(m[0].contains("3.6") && m[0].contains("too old"));
    let half = Fake {
        modules: vec!["pefile"],
        ..all_there()
    };
    let m = check_prerequisites("python3", false, &half);
    assert_eq!(m.len(), 1);
    assert!(
        m[0].contains("python3-capstone") && !m[0].contains("python3-pefile"),
        "{}",
        m[0]
    );
    let none = Fake {
        modules: vec![],
        ..all_there()
    };
    let m = check_prerequisites("python3", false, &none);
    assert!(m[0].contains("python3-capstone and python3-pefile"));
}

#[test]
fn prereq_library_lookup_helpers() {
    let ldconfig = "1234 libs found in cache `/etc/ld.so.cache'\n\tlibvulkan.so.1 (libc6,x86-64) => /usr/lib/libvulkan.so.1\n\tlibvulkan_radeon.so (libc6) => /x\n";
    assert!(ldconfig_lists(ldconfig, "libvulkan.so.1"));
    assert!(!ldconfig_lists(ldconfig, "libvulkan.so"));
    assert!(!ldconfig_lists("", "libvulkan.so.1"));
    let tmp = tempfile::tempdir().unwrap();
    std::fs::write(tmp.path().join("libvulkan.so.1"), "").unwrap();
    assert!(library_in_dirs(
        "libvulkan.so.1",
        &[tmp.path().join("none"), tmp.path().to_path_buf()]
    ));
    assert!(!library_in_dirs(
        "libvulkan.so.1",
        &[tmp.path().join("none")]
    ));
}

#[cfg(unix)]
#[test]
fn prereq_real_system_probe_basics() {
    let sys = RealSystem;
    assert!(sys.on_path("sh"));
    assert!(!sys.on_path("fo2-no-such-program"));
    assert!(sys.run("fo2-no-such-program", &[]).is_none());
    let out = sys.run("sh", &["-c", "echo hi; exit 3"]).unwrap();
    assert_eq!((out.code, out.stdout.trim()), (Some(3), "hi"));
}
