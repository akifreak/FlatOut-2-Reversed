fn main() {
    #[cfg(feature = "cli")]
    if std::env::var("CARGO_CFG_TARGET_OS").unwrap() == "windows" {
        let mut resource = tauri_winres::WindowsResource::new();
        resource
            .set("FileDescription", "bfstool-cli")
            .set(
                "LegalCopyright",
                "Licensed under MIT or Apache-2.0, xNyaDev 2024",
            )
            .set("OriginalFilename", "bfstool-cli.exe")
            .set("ProductName", "bfstool-cli");
        if std::env::var("CARGO_CFG_TARGET_ENV").unwrap() == "gnu" {
            // compile_for passes raw --whole-archive and a relative object path
            // to GCC. compile lets rustc link the resource archive instead.
            resource.compile().unwrap();
        } else {
            resource.compile_for("bfstool-cli").unwrap();
        }
    }
}
