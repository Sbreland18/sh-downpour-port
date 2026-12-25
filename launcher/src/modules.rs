//! Opt-in upscaler modules (CLAUDE.md §11).
//!
//! The build puts each SDK's runtime files beside the game (they come from the pinned SDK
//! downloads in tools/fetch_sdks.py, which the build uses). The launcher keeps a copy of each
//! module's files in `<build>\modules\<id>` and, when a module is off, removes its files from
//! beside the game; on, it puts them back. The game finds a missing runtime at start, logs it
//! and goes on without that upscaler.
//!
//! The DLSS 5 slot is a folder (`dlss5` beside the game, runtime/gpu/dlss5_slot.h) for files
//! from the player's own authorised NVIDIA SDK. The launcher never supplies those files: it
//! copies what the player picks into the folder, or empties it.

use std::fs;
use std::io;
use std::path::{Path, PathBuf};

pub struct Module {
    pub id: &'static str,
    pub name: &'static str,
    /// File names beside the game; a trailing `*` matches a prefix.
    pub files: &'static [&'static str],
}

pub const MODULES: [Module; 3] = [
    Module { id: "dlss", name: "NVIDIA DLSS (with Reflex)", files: &["sl.*", "nvngx_dlss*"] },
    Module { id: "fsr", name: "AMD FSR", files: &["amd_fidelityfx_*"] },
    Module { id: "xess", name: "Intel XeSS", files: &["libxess*", "libxell.dll"] },
];

fn matches(pattern: &str, name: &str) -> bool {
    let name = name.to_ascii_lowercase();
    match pattern.strip_suffix('*') {
        Some(prefix) => name.starts_with(&prefix.to_ascii_lowercase()),
        None => name == pattern.to_ascii_lowercase(),
    }
}

fn store(build_dir: &Path, id: &str) -> PathBuf {
    build_dir.join("modules").join(id)
}

/// Copies each module's files from beside the game into its store, once per build (the
/// store is the master copy from then on).
pub fn capture(game_dir: &Path, build_dir: &Path) -> io::Result<()> {
    for m in &MODULES {
        let dir = store(build_dir, m.id);
        fs::create_dir_all(&dir)?;
        for entry in fs::read_dir(game_dir)?.flatten() {
            let name = entry.file_name().to_string_lossy().to_string();
            if entry.path().is_file() && m.files.iter().any(|p| matches(p, &name)) {
                fs::copy(entry.path(), dir.join(&name))?;
            }
        }
    }
    Ok(())
}

/// Whether a module's files are beside the game now.
pub fn present(game_dir: &Path, m: &Module) -> bool {
    fs::read_dir(game_dir).map(|d| d.flatten().any(|e| m.files.iter().any(|p| matches(p, &e.file_name().to_string_lossy())))).unwrap_or(false)
}

/// Whether the build has the module at all (its store is not empty).
pub fn available(build_dir: &Path, m: &Module) -> bool {
    fs::read_dir(store(build_dir, m.id)).map(|mut d| d.next().is_some()).unwrap_or(false)
}

/// Puts a module's files beside the game (on) or removes them (off). Returns how many files.
pub fn set(game_dir: &Path, build_dir: &Path, m: &Module, on: bool) -> io::Result<usize> {
    let mut n = 0;
    if on {
        for entry in fs::read_dir(store(build_dir, m.id))?.flatten() {
            fs::copy(entry.path(), game_dir.join(entry.file_name()))?;
            n += 1;
        }
    } else {
        for entry in fs::read_dir(game_dir)?.flatten() {
            let name = entry.file_name().to_string_lossy().to_string();
            if entry.path().is_file() && m.files.iter().any(|p| matches(p, &name)) {
                fs::remove_file(entry.path())?;
                n += 1;
            }
        }
    }
    Ok(n)
}

pub fn dlss5_dir(game_dir: &Path) -> PathBuf {
    game_dir.join("dlss5")
}

/// Copies the player's own DLSS 5 files (the .dll files of a folder they pick) into the slot.
pub fn fill_dlss5(game_dir: &Path, from: &Path) -> io::Result<usize> {
    let dir = dlss5_dir(game_dir);
    fs::create_dir_all(&dir)?;
    let mut n = 0;
    for entry in fs::read_dir(from)?.flatten() {
        let name = entry.file_name().to_string_lossy().to_string();
        if entry.path().is_file() && name.to_ascii_lowercase().ends_with(".dll") {
            fs::copy(entry.path(), dir.join(&name))?;
            n += 1;
        }
    }
    if n == 0 {
        return Err(io::Error::other("that folder has no .dll files"));
    }
    Ok(n)
}

pub fn clear_dlss5(game_dir: &Path) -> io::Result<()> {
    let dir = dlss5_dir(game_dir);
    if dir.is_dir() { fs::remove_dir_all(dir) } else { Ok(()) }
}

pub fn dlss5_count(game_dir: &Path) -> usize {
    fs::read_dir(dlss5_dir(game_dir)).map(|d| d.count()).unwrap_or(0)
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn modules_come_and_go() {
        let t = std::env::temp_dir().join("downpour_launcher_modules");
        let _ = fs::remove_dir_all(&t);
        let (game, build) = (t.join("runtime"), t.join("build"));
        fs::create_dir_all(&game).unwrap();
        for f in ["sl.interposer.dll", "sl.dlss.dll", "nvngx_dlss.dll", "amd_fidelityfx_loader_dx12.dll", "libxess.dll", "dstorage.dll"] {
            fs::write(game.join(f), f).unwrap();
        }
        capture(&game, &build).unwrap();
        assert!(MODULES.iter().all(|m| available(&build, m)));
        assert_eq!(set(&game, &build, &MODULES[0], false).unwrap(), 3);
        assert!(!present(&game, &MODULES[0]) && present(&game, &MODULES[1]));
        assert!(game.join("dstorage.dll").is_file(), "other runtimes stay");
        assert_eq!(set(&game, &build, &MODULES[0], true).unwrap(), 3);
        assert_eq!(fs::read_to_string(game.join("sl.dlss.dll")).unwrap(), "sl.dlss.dll");

        let own = t.join("my-sdk");
        fs::create_dir_all(&own).unwrap();
        assert!(fill_dlss5(&game, &own).is_err(), "an empty folder is refused");
        fs::write(own.join("sl.dlss5.dll"), b"x").unwrap();
        fs::write(own.join("readme.txt"), b"x").unwrap();
        assert_eq!(fill_dlss5(&game, &own).unwrap(), 1);
        assert_eq!(dlss5_count(&game), 1);
        clear_dlss5(&game).unwrap();
        assert_eq!(dlss5_count(&game), 0);
    }
}
