//! Add to Steam (CLAUDE.md §11): a non-Steam game shortcut in Steam's own list.
//!
//! Steam keeps them per account in `<Steam>\userdata\<id>\config\shortcuts.vdf`, a binary
//! key-value file:
//!   00 "shortcuts" 00, then per shortcut: 00 "<index>" 00, its fields, 08; then 08 08.
//! A field is 01 name 00 text 00 (text), 02 name 00 u32 little-endian (number), or 00 name 00
//! ... 08 (a nested map, such as "tags").
//!
//! The file is rewritten only while Steam is closed (Steam rewrites it from memory on exit),
//! and the old one is kept beside it as `shortcuts.vdf.downpour-backup-<seconds>`. The other
//! shortcuts are kept byte for byte; one of the same name is replaced.
//!
//! The entry starts the launcher with `--launch`, which starts the game straight away with the
//! active profile (or opens the launcher when the game is not built).

use std::fs;
use std::io;
use std::path::{Path, PathBuf};

pub const APP_NAME: &str = "Silent Hill: Downpour (PC port)";

#[derive(Debug, Clone, PartialEq)]
pub enum Value {
    Text(String),
    Number(u32),
    Map(Vec<(String, Value)>),
}

fn read_cstr(data: &[u8], at: &mut usize) -> io::Result<String> {
    let end = data[*at..].iter().position(|&b| b == 0).ok_or_else(|| io::Error::other("shortcuts.vdf: unterminated text"))?;
    let s = String::from_utf8_lossy(&data[*at..*at + end]).to_string();
    *at += end + 1;
    Ok(s)
}

fn read_map(data: &[u8], at: &mut usize) -> io::Result<Vec<(String, Value)>> {
    let mut out = Vec::new();
    loop {
        let kind = *data.get(*at).ok_or_else(|| io::Error::other("shortcuts.vdf: cut short"))?;
        *at += 1;
        match kind {
            0x08 => return Ok(out),
            0x00 => {
                let name = read_cstr(data, at)?;
                out.push((name, Value::Map(read_map(data, at)?)));
            }
            0x01 => {
                let name = read_cstr(data, at)?;
                out.push((name, Value::Text(read_cstr(data, at)?)));
            }
            0x02 => {
                let name = read_cstr(data, at)?;
                let bytes = data.get(*at..*at + 4).ok_or_else(|| io::Error::other("shortcuts.vdf: cut short"))?;
                *at += 4;
                out.push((name, Value::Number(u32::from_le_bytes(bytes.try_into().unwrap()))));
            }
            k => return Err(io::Error::other(format!("shortcuts.vdf: unknown field type {k:#04x}"))),
        }
    }
}

fn write_map(out: &mut Vec<u8>, map: &[(String, Value)]) {
    for (name, value) in map {
        match value {
            Value::Map(m) => {
                out.push(0x00);
                out.extend_from_slice(name.as_bytes());
                out.push(0);
                write_map(out, m);
            }
            Value::Text(t) => {
                out.push(0x01);
                out.extend_from_slice(name.as_bytes());
                out.push(0);
                out.extend_from_slice(t.as_bytes());
                out.push(0);
            }
            Value::Number(n) => {
                out.push(0x02);
                out.extend_from_slice(name.as_bytes());
                out.push(0);
                out.extend_from_slice(&n.to_le_bytes());
            }
        }
    }
    out.push(0x08);
}

/// The list of shortcuts in a shortcuts.vdf (empty data: none).
pub fn parse(data: &[u8]) -> io::Result<Vec<Vec<(String, Value)>>> {
    if data.is_empty() {
        return Ok(Vec::new());
    }
    let mut at = 0;
    let root = read_map(data, &mut at)?;
    let Some((_, Value::Map(list))) = root.into_iter().find(|(k, _)| k.eq_ignore_ascii_case("shortcuts")) else {
        return Err(io::Error::other("shortcuts.vdf: no shortcuts list"));
    };
    Ok(list.into_iter().filter_map(|(_, v)| if let Value::Map(m) = v { Some(m) } else { None }).collect())
}

pub fn serialize(list: &[Vec<(String, Value)>]) -> Vec<u8> {
    let entries: Vec<(String, Value)> = list.iter().enumerate().map(|(i, m)| (i.to_string(), Value::Map(m.clone()))).collect();
    let mut out = Vec::new();
    write_map(&mut out, &[("shortcuts".to_string(), Value::Map(entries))]);
    out
}

fn crc32(bytes: &[u8]) -> u32 {
    let mut crc = 0xFFFF_FFFFu32;
    for &b in bytes {
        crc ^= b as u32;
        for _ in 0..8 {
            crc = if crc & 1 != 0 { (crc >> 1) ^ 0xEDB8_8320 } else { crc >> 1 };
        }
    }
    !crc
}

fn text<'a>(m: &'a [(String, Value)], key: &str) -> Option<&'a str> {
    m.iter().find(|(k, _)| k.eq_ignore_ascii_case(key)).and_then(|(_, v)| if let Value::Text(t) = v { Some(t.as_str()) } else { None })
}

/// The shortcut that starts the game through the launcher. The app id is the one Steam derives
/// for non-Steam games (from the exe and the name).
pub fn shortcut(launcher: &Path, icon: &Path) -> Vec<(String, Value)> {
    let exe = format!("\"{}\"", launcher.display());
    let appid = crc32(format!("{exe}{APP_NAME}").as_bytes()) | 0x8000_0000;
    let start = format!("\"{}\"", launcher.parent().unwrap_or(Path::new("")).display());
    vec![
        ("appid".into(), Value::Number(appid)),
        ("AppName".into(), Value::Text(APP_NAME.into())),
        ("Exe".into(), Value::Text(exe)),
        ("StartDir".into(), Value::Text(start)),
        ("icon".into(), Value::Text(icon.display().to_string())),
        ("ShortcutPath".into(), Value::Text(String::new())),
        ("LaunchOptions".into(), Value::Text("--launch".into())),
        ("IsHidden".into(), Value::Number(0)),
        ("AllowDesktopConfig".into(), Value::Number(1)),
        ("AllowOverlay".into(), Value::Number(1)),
        ("OpenVR".into(), Value::Number(0)),
        ("Devkit".into(), Value::Number(0)),
        ("DevkitGameID".into(), Value::Text(String::new())),
        ("DevkitOverrideAppID".into(), Value::Number(0)),
        ("LastPlayTime".into(), Value::Number(0)),
        ("FlatpakAppID".into(), Value::Text(String::new())),
        ("tags".into(), Value::Map(Vec::new())),
    ]
}

/// Adds (or replaces) the shortcut in `vdf`, keeping a backup. Returns the backup.
pub fn add_to(vdf: &Path, launcher: &Path, icon: &Path) -> io::Result<Option<PathBuf>> {
    let old = if vdf.is_file() { fs::read(vdf)? } else { Vec::new() };
    let mut list = parse(&old)?;
    list.retain(|m| text(m, "AppName") != Some(APP_NAME));
    list.push(shortcut(launcher, icon));
    let backup = if old.is_empty() {
        None
    } else {
        let stamp = std::time::SystemTime::now().duration_since(std::time::UNIX_EPOCH).map_or(0, |d| d.as_secs());
        let b = vdf.with_file_name(format!("shortcuts.vdf.downpour-backup-{stamp}"));
        fs::write(&b, &old)?;
        Some(b)
    };
    if let Some(parent) = vdf.parent() {
        fs::create_dir_all(parent)?;
    }
    fs::write(vdf, serialize(&list))?;
    Ok(backup)
}

/// Steam's folder (HKCU\Software\Valve\Steam SteamPath) and its accounts' shortcuts.vdf.
pub fn shortcut_files() -> Vec<PathBuf> {
    let Some(steam) = platform::steam_path() else { return Vec::new() };
    let Ok(users) = fs::read_dir(steam.join("userdata")) else { return Vec::new() };
    users
        .flatten()
        .filter(|u| u.file_name().to_string_lossy().chars().all(|c| c.is_ascii_digit()) && u.file_name() != "0")
        .map(|u| u.path().join("config").join("shortcuts.vdf"))
        .collect()
}

pub fn steam_running() -> bool {
    platform::process_running("steam.exe")
}

#[cfg(windows)]
mod platform {
    use std::path::PathBuf;
    use windows::Win32::System::Registry::*;
    use windows::core::*;

    pub fn steam_path() -> Option<PathBuf> {
        let mut buf = [0u16; 520];
        let mut bytes = (buf.len() * 2) as u32;
        let r = unsafe {
            RegGetValueW(HKEY_CURRENT_USER, w!("Software\\Valve\\Steam"), w!("SteamPath"), RRF_RT_REG_SZ, None, Some(buf.as_mut_ptr().cast()), Some(&mut bytes))
        };
        if r.is_err() {
            return None;
        }
        let len = buf.iter().position(|&c| c == 0).unwrap_or(buf.len());
        Some(PathBuf::from(String::from_utf16_lossy(&buf[..len])))
    }

    pub fn process_running(name: &str) -> bool {
        // tasklist, filtered by image name: no extra API surface for one check.
        std::process::Command::new("tasklist")
            .args(["/FI", &format!("IMAGENAME eq {name}"), "/NH"])
            .output()
            .map(|o| String::from_utf8_lossy(&o.stdout).to_ascii_lowercase().contains(&name.to_ascii_lowercase()))
            .unwrap_or(false)
    }
}

#[cfg(not(windows))]
mod platform {
    use std::path::PathBuf;
    pub fn steam_path() -> Option<PathBuf> {
        None
    }
    pub fn process_running(_: &str) -> bool {
        false
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    /// A copy of a real shortcuts.vdf (DOWNPOUR_STEAM_VDF_COPY): read it, add, read it back.
    #[test]
    #[ignore]
    fn real_copy() {
        let Some(copy) = std::env::var_os("DOWNPOUR_STEAM_VDF_COPY") else { return };
        let vdf = PathBuf::from(copy);
        let before = parse(&fs::read(&vdf).unwrap()).unwrap();
        assert_eq!(serialize(&before), fs::read(&vdf).unwrap(), "byte for byte");
        let launcher = PathBuf::from(r"C:\DownpourLauncher\DownpourLauncher.exe");
        add_to(&vdf, &launcher, &launcher).unwrap();
        let after = parse(&fs::read(&vdf).unwrap()).unwrap();
        assert_eq!(&after[..before.len()], &before[..]);
        assert_eq!(after.len(), before.len() + 1);
        println!("{} shortcuts before, {} after", before.len(), after.len());
    }

    #[test]
    fn crc_matches_the_standard() {
        assert_eq!(crc32(b"123456789"), 0xCBF4_3926);
    }

    #[test]
    fn shortcuts_round_trip_and_add() {
        let dir = std::env::temp_dir().join("downpour_launcher_steam");
        let _ = fs::remove_dir_all(&dir);
        fs::create_dir_all(&dir).unwrap();
        // An existing list with another game, tags included.
        let other = vec![
            ("appid".to_string(), Value::Number(0x8123_4567)),
            ("AppName".to_string(), Value::Text("Other Game".into())),
            ("Exe".to_string(), Value::Text("\"C:\\Games\\other.exe\"".into())),
            ("tags".to_string(), Value::Map(vec![("0".into(), Value::Text("favourite".into()))])),
        ];
        let bytes = serialize(&[other.clone()]);
        assert_eq!(serialize(&parse(&bytes).unwrap()), bytes, "byte for byte");
        let vdf = dir.join("shortcuts.vdf");
        fs::write(&vdf, &bytes).unwrap();

        let launcher = PathBuf::from(r"C:\Users\x\AppData\Local\DownpourLauncher\DownpourLauncher.exe");
        let backup = add_to(&vdf, &launcher, &launcher).unwrap().unwrap();
        assert_eq!(fs::read(backup).unwrap(), bytes);
        let list = parse(&fs::read(&vdf).unwrap()).unwrap();
        assert_eq!(list.len(), 2);
        assert_eq!(list[0], other);
        assert_eq!(text(&list[1], "AppName"), Some(APP_NAME));
        assert_eq!(text(&list[1], "LaunchOptions"), Some("--launch"));
        // Adding again replaces, not duplicates.
        add_to(&vdf, &launcher, &launcher).unwrap();
        assert_eq!(parse(&fs::read(&vdf).unwrap()).unwrap().len(), 2);
        // No file yet: one is made, with no backup.
        let fresh = dir.join("u2").join("config").join("shortcuts.vdf");
        assert!(add_to(&fresh, &launcher, &launcher).unwrap().is_none());
        assert_eq!(parse(&fs::read(&fresh).unwrap()).unwrap().len(), 1);
    }
}
