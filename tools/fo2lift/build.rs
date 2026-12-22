use std::path::Path;
use std::process::Command;

fn compile_capstone() {
    let root = Path::new("../../external/capstone");
    let sources = [
        "cs.c",
        "Mapping.c",
        "MCInst.c",
        "MCInstrDesc.c",
        "MCRegisterInfo.c",
        "SStream.c",
        "utils.c",
        "arch/X86/X86ATTInstPrinter.c",
        "arch/X86/X86Disassembler.c",
        "arch/X86/X86DisassemblerDecoder.c",
        "arch/X86/X86InstPrinterCommon.c",
        "arch/X86/X86IntelInstPrinter.c",
        "arch/X86/X86Mapping.c",
        "arch/X86/X86Module.c",
    ];
    assert!(
        root.join("include/capstone/capstone.h").is_file(),
        "Capstone source is missing; initialize the external/capstone submodule"
    );
    // Watch headers and generated tables as well as the compiled translation units.
    for path in ["include", "arch"] {
        println!("cargo:rerun-if-changed={}", root.join(path).display());
    }
    for entry in root.read_dir().expect("read Capstone source directory") {
        let path = entry.expect("read Capstone directory entry").path();
        if path.extension().is_some_and(|ext| ext == "h") {
            println!("cargo:rerun-if-changed={}", path.display());
        }
    }
    for source in sources {
        println!("cargo:rerun-if-changed={}", root.join(source).display());
    }
    println!("cargo:rerun-if-changed=shim/capstone.c");

    cc::Build::new()
        .include(root.join("include"))
        .define("CAPSTONE_USE_SYS_DYN_MEM", None)
        .define("CAPSTONE_HAS_X86", None)
        .std("c11")
        .warnings(false)
        .files(sources.map(|source| root.join(source)))
        .file("shim/capstone.c")
        .compile("fo2lift_capstone");
}

fn git(args: &[&str]) -> Option<String> {
    let output = Command::new("git").args(args).output().ok()?;
    if !output.status.success() {
        return None;
    }
    let text = String::from_utf8(output.stdout).ok()?;
    Some(text.trim_end().to_owned())
}

fn watch_git_path(name: &str) {
    if let Some(path) = git(&["rev-parse", "--git-path", name]) {
        if Path::new(&path).is_file() {
            println!("cargo:rerun-if-changed={path}");
        }
    }
}

fn main() {
    println!("cargo:rerun-if-changed=build.rs");
    watch_git_path("HEAD");
    watch_git_path("packed-refs");
    if let Some(reference) = git(&["symbolic-ref", "-q", "HEAD"]) {
        watch_git_path(&reference);
    }

    let commit = git(&["rev-parse", "--verify", "HEAD"]).unwrap_or_else(|| "unknown".into());
    println!("cargo:rustc-env=FO2LIFT_GIT_COMMIT={commit}");
    compile_capstone();
}
