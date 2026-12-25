// Compiles the interface (ui/app.slint) into Rust at build time, and on Windows gives the exe
// its icon (tools/icon/downpour.ico, original art) so Explorer, shortcuts, Steam and the
// taskbar show it.
use std::path::{Path, PathBuf};
use std::process::Command;

fn main() {
    slint_build::compile("ui/app.slint").expect("ui/app.slint did not compile");
    if std::env::var("CARGO_CFG_TARGET_OS").as_deref() == Ok("windows") {
        windows_icon();
    }
}

/// A resource compiler: LLVM's llvm-rc (the port's build needs LLVM anyway) or Windows' rc.exe.
fn resource_compiler() -> Option<PathBuf> {
    let mut candidates: Vec<PathBuf> = vec!["llvm-rc".into(), "rc".into()];
    if let Some(pf) = std::env::var_os("ProgramFiles") {
        candidates.push(Path::new(&pf).join("LLVM").join("bin").join("llvm-rc.exe"));
    }
    candidates.into_iter().find(|c| Command::new(c).arg("/?").output().is_ok())
}

fn windows_icon() {
    let manifest = PathBuf::from(std::env::var("CARGO_MANIFEST_DIR").unwrap());
    let icon = manifest.join("..").join("tools").join("icon").join("downpour.ico");
    println!("cargo:rerun-if-changed={}", icon.display());
    let out = PathBuf::from(std::env::var("OUT_DIR").unwrap());
    let rc = out.join("launcher_icon.rc");
    let res = out.join("launcher_icon.res");
    let icon_text = icon.canonicalize().unwrap_or(icon).to_string_lossy().trim_start_matches(r"\\?\").replace('\\', "/");
    std::fs::write(&rc, format!("1 ICON \"{icon_text}\"\n")).unwrap();
    let Some(compiler) = resource_compiler() else {
        println!("cargo:warning=no resource compiler (llvm-rc or rc.exe) found: the launcher exe has no icon");
        return;
    };
    let ok = Command::new(&compiler).arg("/nologo").arg("/fo").arg(&res).arg(&rc).status().is_ok_and(|s| s.success());
    if ok {
        // The MSVC linker takes compiled resources as an input file.
        println!("cargo:rustc-link-arg-bins={}", res.display());
    } else {
        println!("cargo:warning={} failed: the launcher exe has no icon", compiler.display());
    }
}
