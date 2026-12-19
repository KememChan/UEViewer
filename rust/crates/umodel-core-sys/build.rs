use std::path::PathBuf;

fn main() {
    let manifest = PathBuf::from(std::env::var("CARGO_MANIFEST_DIR").unwrap());
    let repo = manifest.join("../../..");
    let core_dir = repo.join("Core");
    println!("cargo:rustc-link-search=native={}", core_dir.display());
    println!("cargo:rustc-link-lib=static=umodel_core");
    println!("cargo:rustc-link-search=native={}", repo.join("libs/acl/x64").display());
    println!("cargo:rustc-link-lib=static=ACL");
    println!("cargo:rerun-if-changed={}", core_dir.join("umodel_core.lib").display());
    for lib in [
        "ws2_32", "advapi32", "user32", "shell32", "ole32", "oleaut32", "gdi32",
        "comdlg32", "winmm", "version", "shlwapi", "dbghelp", "bcrypt",
    ] {
        println!("cargo:rustc-link-lib={lib}");
    }
}
