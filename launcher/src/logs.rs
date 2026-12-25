//! Save All Logs (CLAUDE.md §11): one `.zip` for a bug report.
//!
//! It holds:
//! * the launcher's own log (`<data>\logs\launcher.log`, written by [`note`]), its build logs
//!   and each run's console log (`<data>\logs`);
//! * the game's own log beside its executable (`downpour.log`, kernel/runner.cpp) and crash dumps
//!   there (`*.dmp`);
//! * each profile's settings files (graphics.ini, bindings.ini, audio.ini) and mod order
//!   (mods.txt); never saves;
//! * `diagnostic.txt`: the hardware diagnostic, the mode, the profiles, the modules and the
//!   active mods.
//!
//! Nothing from the game's own files goes in.

use std::fs;
use std::io::{self, Write};
use std::path::{Path, PathBuf};
use zip::write::SimpleFileOptions;

fn add_file(zip: &mut zip::ZipWriter<fs::File>, name: &str, path: &Path) -> io::Result<()> {
    zip.start_file(name, SimpleFileOptions::default()).map_err(io::Error::other)?;
    io::copy(&mut fs::File::open(path)?, zip)?;
    Ok(())
}

/// Appends a time-stamped line to the launcher's own log (`<data>\logs\launcher.log`),
/// starting it afresh past 1 MB. Failures are ignored: the log never stops the launcher.
pub fn note(root: &Path, text: &str) {
    let dir = root.join("logs");
    let path = dir.join("launcher.log");
    if fs::metadata(&path).is_ok_and(|m| m.len() > 1 << 20) {
        let _ = fs::rename(&path, dir.join("launcher.old.log"));
    }
    let secs = std::time::SystemTime::now().duration_since(std::time::UNIX_EPOCH).map_or(0, |d| d.as_secs());
    let (day, t) = (secs / 86_400, secs % 86_400);
    let line = format!("[day {day} {:02}:{:02}:{:02} UTC] {text}\n", t / 3600, t / 60 % 60, t % 60);
    let _ = fs::create_dir_all(&dir).and_then(|_| fs::OpenOptions::new().create(true).append(true).open(&path)?.write_all(line.as_bytes()));
}

/// Writes the bundle to `out`; returns how many files went in. `game_dir` is the
/// folder of the game's executable.
pub fn bundle(out: &Path, root: &Path, game_dir: &Path, diagnostic: &str) -> io::Result<usize> {
    let mut zip = zip::ZipWriter::new(fs::File::create(out)?);
    let mut n = 0;
    zip.start_file("diagnostic.txt", SimpleFileOptions::default()).map_err(io::Error::other)?;
    zip.write_all(diagnostic.as_bytes())?;
    n += 1;
    if let Ok(entries) = fs::read_dir(root.join("logs")) {
        for e in entries.flatten() {
            let name = e.file_name().to_string_lossy().to_string();
            if e.path().is_file() && (name.ends_with(".log") || name.ends_with(".txt")) {
                add_file(&mut zip, &format!("logs/{name}"), &e.path())?;
                n += 1;
            }
        }
    }
    if let Ok(profiles) = fs::read_dir(root.join("profiles")) {
        for p in profiles.flatten() {
            let profile = p.file_name().to_string_lossy().to_string();
            for (file, name) in [("config/graphics.ini", "graphics.ini"), ("config/bindings.ini", "bindings.ini"), ("config/audio.ini", "audio.ini"), ("mods.txt", "mods.txt")] {
                let path = p.path().join(file);
                if path.is_file() {
                    add_file(&mut zip, &format!("profiles/{profile}/{name}"), &path)?;
                    n += 1;
                }
            }
        }
    }
    // The game's own log and crash dumps.
    let own = format!("{}.log", crate::manifest::GAME.id);
    for e in fs::read_dir(game_dir).into_iter().flatten().flatten() {
        let name = e.file_name().to_string_lossy().to_string();
        if name.eq_ignore_ascii_case(&own) {
            add_file(&mut zip, &format!("game/{name}"), &e.path())?;
            n += 1;
        } else if name.to_ascii_lowercase().ends_with(".dmp") {
            add_file(&mut zip, &format!("crash/{name}"), &e.path())?;
            n += 1;
        }
    }
    zip.finish().map_err(io::Error::other)?;
    Ok(n)
}

/// Where the bundle goes: the user's Desktop, else the data folder.
pub fn default_target(root: &Path) -> PathBuf {
    let stamp = std::time::SystemTime::now().duration_since(std::time::UNIX_EPOCH).map_or(0, |d| d.as_secs());
    let name = format!("Downpour-logs-{stamp}.zip");
    std::env::var_os("USERPROFILE").map(|h| PathBuf::from(h).join("Desktop")).filter(|d| d.is_dir()).unwrap_or_else(|| root.to_path_buf()).join(name)
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn bundle_has_logs_and_settings_but_no_saves() {
        let root = std::env::temp_dir().join("downpour_launcher_logs");
        let _ = fs::remove_dir_all(&root);
        fs::create_dir_all(root.join("logs")).unwrap();
        fs::write(root.join("logs").join("build-1.log"), b"build").unwrap();
        let p = root.join("profiles").join("Default");
        fs::create_dir_all(p.join("config")).unwrap();
        fs::create_dir_all(p.join("saves")).unwrap();
        fs::write(p.join("config").join("graphics.ini"), b"Preset = custom").unwrap();
        fs::write(p.join("saves").join("slot1.sav"), b"secret progress").unwrap();
        fs::write(p.join("mods.txt"), b"Night Paint").unwrap();
        let game = root.join("game");
        fs::create_dir_all(&game).unwrap();
        fs::write(game.join("DownpourRecomp-crash.dmp"), b"dump").unwrap();
        fs::write(game.join("downpour.log"), b"[KERNEL] log").unwrap();
        fs::write(game.join("DownpourRecomp.exe"), b"not a log").unwrap();
        note(&root, "launcher started");
        let out = root.join("bundle.zip");
        assert_eq!(bundle(&out, &root, &game, "GPU: test").unwrap(), 7);
        let mut z = zip::ZipArchive::new(fs::File::open(&out).unwrap()).unwrap();
        let mut names: Vec<String> = (0..z.len()).map(|i| z.by_index(i).unwrap().name().unwrap().to_string()).collect();
        names.sort();
        assert_eq!(
            names,
            [
                "crash/DownpourRecomp-crash.dmp",
                "diagnostic.txt",
                "game/downpour.log",
                "logs/build-1.log",
                "logs/launcher.log",
                "profiles/Default/graphics.ini",
                "profiles/Default/mods.txt"
            ]
        );
    }
}
