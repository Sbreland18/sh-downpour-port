//! The mod manager (CLAUDE.md §11).
//!
//! * The library is `<data>\mods\<name>\`, one folder per mod, laid out like the game's
//!   `mods` folder (loose files by their game path, `materials\` for material overrides).
//!   A folder or a `.zip` dropped on the window, or added with the buttons, is copied in.
//! * Each profile's `mods.txt` lists its active mods in load order, first wins.
//! * At launch the profile's `active-mods` folder is made afresh: the
//!   active mods from last to first, so the first
//!   one's files are the ones left. Files are hard-linked where the drive allows, so even a
//!   large texture pack costs no copy.

use std::fs;
use std::io;
use std::path::{Path, PathBuf};

pub fn library(root: &Path) -> PathBuf {
    root.join("mods")
}

pub fn list_library(root: &Path) -> Vec<String> {
    let mut names: Vec<String> = fs::read_dir(library(root))
        .map(|d| d.flatten().filter(|e| e.path().is_dir()).map(|e| e.file_name().to_string_lossy().to_string()).collect())
        .unwrap_or_default();
    names.sort_by_key(|n| n.to_lowercase());
    names
}

fn safe_name(raw: &str) -> String {
    let name: String = raw.chars().map(|c| if c.is_alphanumeric() || " -_.()".contains(c) { c } else { '_' }).collect();
    let name = name.trim().trim_matches('.').to_string();
    if name.is_empty() { "mod".into() } else { name.chars().take(64).collect() }
}

fn unused_name(root: &Path, base: &str) -> String {
    let mut name = base.to_string();
    let mut n = 2;
    while library(root).join(&name).exists() {
        name = format!("{base} ({n})");
        n += 1;
    }
    name
}

/// Adds a folder or a `.zip` to the library. Returns the mod's name.
pub fn add(root: &Path, from: &Path) -> io::Result<String> {
    fs::create_dir_all(library(root))?;
    let stem = from.file_stem().and_then(|s| s.to_str()).unwrap_or("mod");
    let name = unused_name(root, &safe_name(stem));
    let dest = library(root).join(&name);
    if from.is_dir() {
        copy_tree(from, &dest)?;
    } else if from.extension().and_then(|e| e.to_str()).is_some_and(|e| e.eq_ignore_ascii_case("zip")) {
        let mut archive = zip::ZipArchive::new(fs::File::open(from)?).map_err(io::Error::other)?;
        fs::create_dir_all(&dest)?;
        for i in 0..archive.len() {
            let mut file = archive.by_index(i).map_err(io::Error::other)?;
            // enclosed_name() refuses names that would leave the folder ("..", absolute).
            let Some(rel) = file.enclosed_name() else { continue };
            let out = dest.join(rel);
            if file.is_dir() {
                fs::create_dir_all(&out)?;
            } else {
                if let Some(parent) = out.parent() {
                    fs::create_dir_all(parent)?;
                }
                io::copy(&mut file, &mut fs::File::create(&out)?)?;
            }
        }
        // A zip holding one top folder: use its contents.
        let entries: Vec<_> = fs::read_dir(&dest)?.flatten().collect();
        if entries.len() == 1 && entries[0].path().is_dir() {
            let inner = entries[0].path();
            let tmp = library(root).join(format!("{name}.unpacking"));
            fs::rename(&inner, &tmp)?;
            fs::remove_dir_all(&dest)?;
            fs::rename(&tmp, &dest)?;
        }
    } else {
        return Err(io::Error::other("a mod is a folder or a .zip"));
    }
    Ok(name)
}

/// Moves a mod to `<data>\trash`; nothing is erased.
pub fn remove(root: &Path, name: &str) -> io::Result<()> {
    let stamp = std::time::SystemTime::now().duration_since(std::time::UNIX_EPOCH).map_or(0, |d| d.as_secs());
    fs::create_dir_all(root.join("trash"))?;
    fs::rename(library(root).join(name), root.join("trash").join(format!("mod-{name}-{stamp}")))
}

/// A profile's active mods, in load order (missing ones dropped).
pub fn active(profile_dir: &Path, root: &Path) -> Vec<String> {
    let have = list_library(root);
    fs::read_to_string(profile_dir.join("mods.txt"))
        .unwrap_or_default()
        .lines()
        .map(str::trim)
        .filter(|l| !l.is_empty() && !l.starts_with('#'))
        .filter(|l| have.iter().any(|h| h == l))
        .map(String::from)
        .collect()
}

pub fn save_active(profile_dir: &Path, names: &[String]) -> io::Result<()> {
    let mut text = String::from("# Active mods, in load order (first wins); one folder name of <data>\\mods per line\n");
    for n in names {
        text.push_str(n);
        text.push('\n');
    }
    fs::write(profile_dir.join("mods.txt"), text)
}

fn link_or_copy(from: &Path, to: &Path) -> io::Result<()> {
    if to.exists() {
        fs::remove_file(to)?;
    }
    fs::hard_link(from, to).or_else(|_| fs::copy(from, to).map(|_| ()))
}

fn overlay(from: &Path, to: &Path) -> io::Result<u64> {
    fs::create_dir_all(to)?;
    let mut n = 0;
    for entry in fs::read_dir(from)?.flatten() {
        let target = to.join(entry.file_name());
        if entry.file_type()?.is_dir() {
            n += overlay(&entry.path(), &target)?;
        } else {
            link_or_copy(&entry.path(), &target)?;
            n += 1;
        }
    }
    Ok(n)
}

/// Makes `active` afresh from the profile's active mods.
/// Returns how many files it holds.
pub fn assemble(active_dir: &Path, root: &Path, profile_dir: &Path) -> io::Result<u64> {
    if active_dir.is_dir() {
        fs::remove_dir_all(active_dir)?;
    }
    fs::create_dir_all(active_dir)?;
    let mut n = 0;
    for name in active(profile_dir, root).iter().rev() {
        n += overlay(&library(root).join(name), active_dir)?;
    }
    Ok(n)
}

pub fn copy_tree(from: &Path, to: &Path) -> io::Result<()> {
    fs::create_dir_all(to)?;
    for entry in fs::read_dir(from)? {
        let entry = entry?;
        let target = to.join(entry.file_name());
        if entry.file_type()?.is_dir() {
            copy_tree(&entry.path(), &target)?;
        } else {
            fs::copy(entry.path(), target)?;
        }
    }
    Ok(())
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::io::Write;

    #[test]
    fn library_order_and_assembly() {
        let root = std::env::temp_dir().join("downpour_launcher_mods");
        let _ = fs::remove_dir_all(&root);
        let profile = root.join("profiles").join("P");
        fs::create_dir_all(&profile).unwrap();

        // A folder mod and a zip mod (one top folder, plus an entry that tries to escape).
        let src = root.join("src").join("Wet Walls");
        fs::create_dir_all(src.join("materials")).unwrap();
        fs::write(src.join("materials").join("A.dds"), b"wet").unwrap();
        fs::write(src.join("readme.txt"), b"wet").unwrap();
        let zip_path = root.join("src").join("Dry Walls.zip");
        {
            let mut z = zip::ZipWriter::new(fs::File::create(&zip_path).unwrap());
            let o = zip::write::SimpleFileOptions::default();
            z.start_file("Dry Walls/materials/A.dds", o).unwrap();
            z.write_all(b"dry").unwrap();
            z.start_file("Dry Walls/materials/B.dds", o).unwrap();
            z.write_all(b"dry").unwrap();
            z.start_file("../escape.txt", o).unwrap();
            z.write_all(b"no").unwrap();
            z.finish().unwrap();
        }
        assert_eq!(add(&root, &src).unwrap(), "Wet Walls");
        assert_eq!(add(&root, &zip_path).unwrap(), "Dry Walls");
        assert_eq!(add(&root, &src).unwrap(), "Wet Walls (2)");
        assert!(!root.join("escape.txt").exists() && !library(&root).join("escape.txt").exists());
        assert!(library(&root).join("Dry Walls").join("materials").join("B.dds").is_file());

        // Wet first: its A.dds wins; B.dds comes from Dry.
        save_active(&profile, &["Wet Walls".into(), "Dry Walls".into(), "Gone".into()]).unwrap();
        assert_eq!(active(&profile, &root), vec!["Wet Walls".to_string(), "Dry Walls".to_string()]);
        let out = profile.join("active-mods");
        assemble(&out, &root, &profile).unwrap();
        assert_eq!(fs::read(out.join("materials").join("A.dds")).unwrap(), b"wet");
        assert_eq!(fs::read(out.join("materials").join("B.dds")).unwrap(), b"dry");

        // Reordered: Dry wins; and a mod turned off leaves nothing behind.
        save_active(&profile, &["Dry Walls".into(), "Wet Walls".into()]).unwrap();
        assemble(&out, &root, &profile).unwrap();
        assert_eq!(fs::read(out.join("materials").join("A.dds")).unwrap(), b"dry");
        save_active(&profile, &[]).unwrap();
        assemble(&out, &root, &profile).unwrap();
        assert!(!out.join("materials").exists());
        // The library is untouched by the hard links being removed.
        assert_eq!(fs::read(library(&root).join("Wet Walls").join("materials").join("A.dds")).unwrap(), b"wet");

        remove(&root, "Wet Walls (2)").unwrap();
        assert_eq!(list_library(&root).len(), 2);
    }
}
