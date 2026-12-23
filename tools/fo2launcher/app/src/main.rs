//! The launcher binary. Placeholder until L0 (the GPUI spike) and L3 (the UI) fill it.
//! Owner: L0, then L3.

fn main() {
    let arg = std::env::args().nth(1).unwrap_or_default();
    match arg.as_str() {
        "--version" => println!("FlatOut2Recomp-Launcher {}", env!("CARGO_PKG_VERSION")),
        _ => {
            eprintln!("usage: FlatOut2Recomp-Launcher --version");
            std::process::exit(2);
        }
    }
}
