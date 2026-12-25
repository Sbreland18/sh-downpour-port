//! Install modes and profiles (CLAUDE.md §11).
//!
//! * **Install** copies the launcher to `%LOCALAPPDATA%\DownpourLauncher` and puts shortcuts
//!   in the user's own Start Menu and Desktop folders. That needs no admin rights and no UAC.
//! * **Run Portable** keeps everything next to the launcher. A `DownpourLauncher.portable`
//!   file marks such a folder.
//! * **Profiles** live in `<root>\profiles\<name>`, each with its own `config` folder
//!   (graphics.ini, bindings.ini, audio.ini), `saves` folder (saves and achievements) and mod
//!   list. The game gets them through `--config-dir`, `--save-dir` and `--mods-dir`.
//!
//! The data root holds `profiles\`, `builds\`, `mods\`, `logs\` and `launcher.ini`. A deleted
//! profile goes to `trash\`; it is not erased.

use std::fs;
use std::io;
use std::path::{Path, PathBuf};

pub const APP_DIR: &str = "DownpourLauncher";
#[cfg(windows)]
pub const EXE_NAME: &str = "DownpourLauncher.exe";
#[cfg(not(windows))]
pub const EXE_NAME: &str = "DownpourLauncher";
pub const PORTABLE_MARK: &str = "DownpourLauncher.portable";
#[cfg(windows)]
pub const SHORTCUT_NAME: &str = "Silent Hill Downpour Launcher.lnk";
/// Outside Windows: an application-menu entry (freedesktop .desktop file).
#[cfg(not(windows))]
pub const SHORTCUT_NAME: &str = "downpour-launcher.desktop";

/// What Install adds, for the install dialog.
pub fn shortcut_text() -> &'static str {
    if cfg!(windows) {
        "adds Start Menu and Desktop shortcuts. Your user only: no admin rights, no UAC prompt."
    } else {
        "adds an application-menu entry (~/.local/share/applications). Your user only: no root, no sudo."
    }
}
const SETTINGS: &str = "launcher.ini";
pub const DEFAULT_PROFILE: &str = "Default";

#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum Mode {
    /// Running from %LOCALAPPDATA%\DownpourLauncher.
    Installed,
    /// Running from a folder marked portable.
    Portable,
    /// Neither yet: the player picks one. Until then, data goes where Install would put it.
    Undecided,
}

#[derive(Clone, Debug)]
pub struct Layout {
    pub mode: Mode,
    /// Where profiles, builds, mods and logs live.
    pub root: PathBuf,
    /// The install folder (%LOCALAPPDATA%\DownpourLauncher).
    pub install_dir: PathBuf,
    /// The folder the running launcher is in.
    pub exe_dir: PathBuf,
}

fn same_dir(a: &Path, b: &Path) -> bool {
    match (a.canonicalize(), b.canonicalize()) {
        (Ok(a), Ok(b)) => a == b,
        _ => false,
    }
}

/// Works out the mode from where the launcher runs. `local_app_data` is %LOCALAPPDATA%
/// (tests pass a scratch folder).
pub fn detect(exe_dir: &Path, local_app_data: &Path) -> Layout {
    let install_dir = local_app_data.join(APP_DIR);
    let (mode, root) = if exe_dir.join(PORTABLE_MARK).is_file() {
        (Mode::Portable, exe_dir.to_path_buf())
    } else if same_dir(exe_dir, &install_dir) {
        (Mode::Installed, install_dir.clone())
    } else {
        (Mode::Undecided, install_dir.clone())
    };
    Layout { mode, root, install_dir, exe_dir: exe_dir.to_path_buf() }
}

fn make_tree(root: &Path) -> io::Result<()> {
    for dir in ["profiles", "builds", "mods", "logs"] {
        fs::create_dir_all(root.join(dir))?;
    }
    if !root.join(SETTINGS).is_file() {
        fs::write(root.join(SETTINGS), format!("# Downpour launcher settings\nProfile = {DEFAULT_PROFILE}\n"))?;
    }
    ensure_profile(root, DEFAULT_PROFILE)?;
    Ok(())
}

/// Install: copies `exe` into the install folder and makes the shortcuts. Returns what it did,
/// one line each. `shortcut_dirs` are the Start Menu Programs and Desktop folders.
/// The launcher's own file. Inside an AppImage, `current_exe` is the binary in the read-only
/// mount (`/tmp/.mount_*/usr/bin`), which goes away when the launcher exits, so use the
/// AppImage file itself (the runtime puts its path in `$APPIMAGE`): Install copies it,
/// Run Portable keeps its data beside it, and Steam and shortcuts start it.
pub fn launcher_exe() -> PathBuf {
    if cfg!(target_os = "linux") {
        if let Some(image) = std::env::var_os("APPIMAGE").map(PathBuf::from).filter(|p| p.is_file()) {
            return image;
        }
    }
    std::env::current_exe().unwrap_or_default()
}

/// The folder that holds `launcher_exe()`.
pub fn launcher_dir() -> PathBuf {
    launcher_exe().parent().map(Path::to_path_buf).unwrap_or_default()
}

pub fn install(layout: &Layout, exe: &Path, shortcut_dirs: &[PathBuf]) -> io::Result<Vec<String>> {
    let mut done = Vec::new();
    fs::create_dir_all(&layout.install_dir)?;
    let target = layout.install_dir.join(EXE_NAME);
    if !same_dir(exe, &target) {
        fs::copy(exe, &target)?;
        done.push(format!("copied the launcher to {}", target.display()));
    }
    make_tree(&layout.install_dir)?;
    for dir in shortcut_dirs {
        fs::create_dir_all(dir)?;
        let link = dir.join(SHORTCUT_NAME);
        platform::make_shortcut(&link, &target, &layout.install_dir, "Silent Hill: Downpour PC port: launcher and builder")?;
        done.push(format!("shortcut {}", link.display()));
    }
    Ok(done)
}

/// Run Portable: marks the launcher's own folder and makes the data folders beside it.
pub fn make_portable(layout: &Layout) -> io::Result<()> {
    fs::write(
        layout.exe_dir.join(PORTABLE_MARK),
        "This folder is a portable Downpour launcher: its profiles, builds, mods and caches stay here.\n",
    )?;
    make_tree(&layout.exe_dir)
}

/// Uninstall (installed mode): removes the shortcuts that point at the installed launcher,
/// the builds, logs, trash, Steam icons and the launcher's source clone, and, unless
/// `keep_profiles`, the profiles (saves, settings), the mods and
/// launcher.ini. The running launcher itself is removed after it exits (see `remove_after_exit`). Returns what it did, one line each.
pub fn uninstall(layout: &Layout, shortcut_dirs: &[PathBuf], keep_profiles: bool) -> io::Result<Vec<String>> {
    if layout.mode == Mode::Portable {
        return Err(io::Error::other("a portable launcher is uninstalled by deleting its folder"));
    }
    let mut done = Vec::new();
    let installed_exe = layout.install_dir.join(EXE_NAME);
    for dir in shortcut_dirs {
        let link = dir.join(SHORTCUT_NAME);
        if link.is_file() && platform::shortcut_target(&link).is_ok_and(|t| same_dir(&t, &installed_exe)) {
            fs::remove_file(&link)?;
            done.push(format!("removed shortcut {}", link.display()));
        }
    }
    let mut parts = vec!["builds", "logs", "trash", "source", "icons"];
    if !keep_profiles {
        parts.extend(["profiles", "mods", SETTINGS]);
    }
    for part in parts {
        let path = layout.install_dir.join(part);
        if path.is_dir() {
            fs::remove_dir_all(&path)?;
            done.push(format!("removed {}", path.display()));
        } else if path.is_file() {
            fs::remove_file(&path)?;
            done.push(format!("removed {}", path.display()));
        }
    }
    if keep_profiles {
        done.push(format!("kept profiles, mods and settings in {}", layout.install_dir.display()));
    }
    Ok(done)
}

/// Removes the installed launcher exe (and its folder, if then empty) once this process has
/// exited: a running exe cannot delete itself. A hidden PowerShell waits for this process id.
pub fn remove_after_exit(layout: &Layout) -> io::Result<()> {
    let exe = layout.install_dir.join(EXE_NAME);
    if !cfg!(windows) {
        // Elsewhere a running program's file can be unlinked straight away.
        fs::remove_file(&exe)?;
        let _ = fs::remove_file(layout.install_dir.join("downpour.png")); // the menu entry's icon
        let _ = fs::remove_dir(&layout.install_dir);
        return Ok(());
    }
    let quote = |p: &Path| p.display().to_string().replace('\'', "''");
    let script = format!(
        "Wait-Process -Id {pid} -Timeout 120 -ErrorAction SilentlyContinue; \
         for ($i = 0; $i -lt 20 -and (Test-Path -LiteralPath '{exe}'); $i++) {{ \
           Remove-Item -LiteralPath '{exe}' -Force -ErrorAction SilentlyContinue; Start-Sleep -Milliseconds 250 }}; \
         if (-not (Get-ChildItem -LiteralPath '{dir}' -Force -ErrorAction SilentlyContinue)) {{ \
           Remove-Item -LiteralPath '{dir}' -Force -ErrorAction SilentlyContinue }}",
        pid = std::process::id(),
        exe = quote(&exe),
        dir = quote(&layout.install_dir),
    );
    let mut cmd = std::process::Command::new("powershell");
    cmd.args(["-NoProfile", "-NonInteractive", "-WindowStyle", "Hidden", "-Command", &script]);
    #[cfg(windows)]
    {
        use std::os::windows::process::CommandExt;
        cmd.creation_flags(0x0800_0000); // CREATE_NO_WINDOW
    }
    cmd.spawn().map(|_| ())
}

/// The data folders for an undecided launcher, so the steps work before the choice.
pub fn prepare(layout: &Layout) -> io::Result<()> {
    make_tree(&layout.root)
}

/// The Start Menu Programs and Desktop folders of this user (outside Windows, the
/// applications folder of the menu).
pub fn shortcut_dirs() -> Vec<PathBuf> {
    platform::shortcut_dirs()
}

// ---- profiles ----

/// A profile name that is safe as a folder name: letters, digits, space, - and _.
pub fn valid_profile_name(name: &str) -> bool {
    let name = name.trim();
    !name.is_empty()
        && name.len() <= 32
        && name.chars().all(|c| c.is_alphanumeric() || c == ' ' || c == '-' || c == '_')
        && !name.eq_ignore_ascii_case("trash")
}

pub fn profile_dir(root: &Path, name: &str) -> PathBuf {
    root.join("profiles").join(name.trim())
}

pub fn ensure_profile(root: &Path, name: &str) -> io::Result<PathBuf> {
    if !valid_profile_name(name) {
        return Err(io::Error::other(format!("\"{name}\" cannot be a profile name (letters, digits, space, - and _; up to 32)")));
    }
    let dir = profile_dir(root, name);
    fs::create_dir_all(dir.join("config"))?;
    fs::create_dir_all(dir.join("saves"))?;
    if !dir.join("mods.txt").is_file() {
        fs::write(dir.join("mods.txt"), "# Active mods, in load order (first wins); one folder name of <data>\\mods per line\n")?;
    }
    Ok(dir)
}

pub fn list_profiles(root: &Path) -> Vec<String> {
    let mut names: Vec<String> = fs::read_dir(root.join("profiles"))
        .map(|entries| {
            entries
                .flatten()
                .filter(|e| e.path().is_dir())
                .filter_map(|e| e.file_name().to_str().map(String::from))
                .filter(|n| valid_profile_name(n))
                .collect()
        })
        .unwrap_or_default();
    names.sort_by_key(|n| n.to_lowercase());
    names
}

/// Moves a profile to `<root>\trash\<name>-<seconds>`; the last profile is kept.
pub fn delete_profile(root: &Path, name: &str) -> io::Result<PathBuf> {
    if list_profiles(root).len() <= 1 {
        return Err(io::Error::other("the last profile cannot be deleted"));
    }
    let from = profile_dir(root, name);
    let stamp = std::time::SystemTime::now().duration_since(std::time::UNIX_EPOCH).map_or(0, |d| d.as_secs());
    let to = root.join("trash").join(format!("{}-{stamp}", name.trim()));
    fs::create_dir_all(root.join("trash"))?;
    fs::rename(&from, &to)?;
    Ok(to)
}

pub fn read_setting(root: &Path, key: &str) -> Option<String> {
    let text = fs::read_to_string(root.join(SETTINGS)).ok()?;
    text.lines().find_map(|line| {
        let (k, v) = line.split_once('=')?;
        (k.trim().eq_ignore_ascii_case(key)).then(|| v.trim().to_string())
    })
}

pub fn write_setting(root: &Path, key: &str, value: &str) -> io::Result<()> {
    let text = fs::read_to_string(root.join(SETTINGS)).unwrap_or_default();
    let mut found = false;
    let mut lines: Vec<String> = text
        .lines()
        .map(|line| match line.split_once('=') {
            Some((k, _)) if k.trim().eq_ignore_ascii_case(key) => {
                found = true;
                format!("{key} = {value}")
            }
            _ => line.to_string(),
        })
        .collect();
    if !found {
        lines.push(format!("{key} = {value}"));
    }
    fs::write(root.join(SETTINGS), lines.join("\n") + "\n")
}

/// The profile in use (launcher.ini Profile), falling back to the first one there is.
pub fn active_profile(root: &Path) -> String {
    let names = list_profiles(root);
    match read_setting(root, "Profile") {
        Some(p) if names.iter().any(|n| n == &p) => p,
        _ => names.into_iter().next().unwrap_or_else(|| DEFAULT_PROFILE.into()),
    }
}

/// Writes the port's icon (tools/icon, original art) to `<data>/icons/` for the Steam entry and
/// returns the file (an .ico on Windows, a .png elsewhere, as Steam shows them).
pub fn write_icon(root: &Path) -> io::Result<PathBuf> {
    let (bytes, name): (&[u8], &str) =
        if cfg!(windows) { (include_bytes!("../../tools/icon/downpour.ico"), "downpour.ico") } else { (include_bytes!("../../tools/icon/downpour-256.png"), "downpour.png") };
    let dir = root.join("icons");
    fs::create_dir_all(&dir)?;
    let path = dir.join(name);
    fs::write(&path, bytes)?;
    Ok(path)
}

/// The game's command-line arguments for a profile: its config, save and active-mods folders.
pub fn game_args(root: &Path, profile: &str) -> Vec<String> {
    let dir = profile_dir(root, profile);
    vec![
        "--config-dir".into(),
        dir.join("config").display().to_string(),
        "--save-dir".into(),
        dir.join("saves").display().to_string(),
        "--mods-dir".into(),
        dir.join("active-mods").display().to_string(),
    ]
}

#[cfg(windows)]
mod platform {
    use std::io;
    use std::os::windows::ffi::OsStrExt;
    use std::path::{Path, PathBuf};
    use windows::Win32::System::Com::*;
    use windows::Win32::UI::Shell::*;
    use windows::core::*;

    fn wide(p: &Path) -> Vec<u16> {
        p.as_os_str().encode_wide().chain([0]).collect()
    }

    fn com<T>(r: Result<T>) -> io::Result<T> {
        r.map_err(|e| io::Error::other(format!("shortcut: {e}")))
    }

    pub fn make_shortcut(link: &Path, target: &Path, work_dir: &Path, description: &str) -> io::Result<()> {
        unsafe {
            // S_FALSE (already initialised on this thread) is fine.
            let _ = CoInitializeEx(None, COINIT_APARTMENTTHREADED);
            let shell: IShellLinkW = com(CoCreateInstance(&ShellLink, None, CLSCTX_INPROC_SERVER))?;
            com(shell.SetPath(PCWSTR(wide(target).as_ptr())))?;
            com(shell.SetWorkingDirectory(PCWSTR(wide(work_dir).as_ptr())))?;
            let desc: Vec<u16> = description.encode_utf16().chain([0]).collect();
            com(shell.SetDescription(PCWSTR(desc.as_ptr())))?;
            com(shell.SetIconLocation(PCWSTR(wide(target).as_ptr()), 0))?;
            let file: IPersistFile = com(shell.cast())?;
            com(file.Save(PCWSTR(wide(link).as_ptr()), true))?;
        }
        Ok(())
    }

    /// Reads a shortcut's target back.
    pub fn shortcut_target(link: &Path) -> io::Result<PathBuf> {
        unsafe {
            let _ = CoInitializeEx(None, COINIT_APARTMENTTHREADED);
            let shell: IShellLinkW = com(CoCreateInstance(&ShellLink, None, CLSCTX_INPROC_SERVER))?;
            let file: IPersistFile = com(shell.cast())?;
            com(file.Load(PCWSTR(wide(link).as_ptr()), STGM_READ))?;
            let mut buf = [0u16; 520];
            com(shell.GetPath(&mut buf, std::ptr::null_mut(), 0))?;
            let len = buf.iter().position(|&c| c == 0).unwrap_or(buf.len());
            Ok(PathBuf::from(String::from_utf16_lossy(&buf[..len])))
        }
    }

    fn known(id: &GUID) -> Option<PathBuf> {
        unsafe {
            let p = SHGetKnownFolderPath(id, KF_FLAG_DEFAULT, None).ok()?;
            let s = p.to_string().ok();
            CoTaskMemFree(Some(p.0 as *const _));
            s.map(PathBuf::from)
        }
    }

    pub fn shortcut_dirs() -> Vec<PathBuf> {
        [known(&FOLDERID_Programs), known(&FOLDERID_Desktop)].into_iter().flatten().collect()
    }
}

#[cfg(not(windows))]
mod platform {
    use std::fs;
    use std::io;
    use std::path::{Path, PathBuf};

    /// The icon (tools/icon/downpour-256.png), written beside the launcher for the entry.
    const ICON: &[u8] = include_bytes!("../../tools/icon/downpour-256.png");

    fn quote(path: &Path) -> String {
        // Desktop Entry Exec quoting: double quotes, with \ " ` $ escaped.
        let mut out = String::from("\"");
        for c in path.display().to_string().chars() {
            if matches!(c, '"' | '`' | '$' | '\\') {
                out.push('\\');
            }
            out.push(c);
        }
        out.push('"');
        out
    }

    /// An application-menu entry: `link` is a .desktop file.
    pub fn make_shortcut(link: &Path, target: &Path, work_dir: &Path, description: &str) -> io::Result<()> {
        let icon = work_dir.join("downpour.png");
        fs::write(&icon, ICON)?;
        let text = format!(
            "[Desktop Entry]\nType=Application\nVersion=1.0\nName=Silent Hill Downpour Launcher\nComment={description}\n\
             Exec={}\nPath={}\nIcon={}\nTerminal=false\nCategories=Game;\nStartupWMClass=DownpourLauncher\n",
            quote(target),
            work_dir.display(),
            icon.display()
        );
        fs::write(link, text)
    }

    /// The Exec= program of a .desktop file.
    pub fn shortcut_target(link: &Path) -> io::Result<PathBuf> {
        let text = fs::read_to_string(link)?;
        let exec = text.lines().find_map(|l| l.strip_prefix("Exec=")).ok_or_else(|| io::Error::other("no Exec= line"))?;
        let exec = exec.trim();
        let path = if let Some(rest) = exec.strip_prefix('"') {
            let mut out = String::new();
            let mut chars = rest.chars();
            while let Some(c) = chars.next() {
                match c {
                    '\\' => out.extend(chars.next()),
                    '"' => break,
                    c => out.push(c),
                }
            }
            out
        } else {
            exec.split_whitespace().next().unwrap_or("").to_string()
        };
        Ok(PathBuf::from(path))
    }

    /// $XDG_DATA_HOME/applications, else ~/.local/share/applications.
    pub fn shortcut_dirs() -> Vec<PathBuf> {
        std::env::var_os("XDG_DATA_HOME")
            .map(PathBuf::from)
            .or_else(|| std::env::var_os("HOME").map(|h| PathBuf::from(h).join(".local").join("share")))
            .map(|d| vec![d.join("applications")])
            .unwrap_or_default()
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn uninstall_keeps_or_removes_profiles() {
        let t = std::env::temp_dir().join("downpour_launcher_uninstall");
        let _ = fs::remove_dir_all(&t);
        let lad = t.join("LAD");
        let src_dir = t.join("dl");
        fs::create_dir_all(&src_dir).unwrap();
        let exe = src_dir.join(EXE_NAME);
        fs::write(&exe, b"exe").unwrap();
        let shortcuts = vec![t.join("Start"), t.join("Desktop")];
        let layout = detect(&src_dir, &lad);
        install(&layout, &exe, &shortcuts).unwrap();
        // Someone else's shortcut of the same name, pointing elsewhere, is left alone.
        fs::create_dir_all(t.join("Other")).unwrap();
        platform::make_shortcut(&t.join("Other").join(SHORTCUT_NAME), &exe, &src_dir, "x").unwrap();
        let mut dirs = shortcuts.clone();
        dirs.push(t.join("Other"));
        let installed = detect(&layout.install_dir, &lad);
        assert_eq!(installed.mode, Mode::Installed);
        fs::create_dir_all(installed.root.join("builds").join("current")).unwrap();
        fs::create_dir_all(installed.root.join("mods").join("Night Paint")).unwrap();
        fs::create_dir_all(installed.root.join("icons")).unwrap();

        uninstall(&installed, &dirs, true).unwrap();
        assert!(installed.root.join("mods").join("Night Paint").is_dir(), "mods kept");
        assert!(!installed.root.join("icons").exists());
        assert!(!shortcuts[0].join(SHORTCUT_NAME).exists() && !shortcuts[1].join(SHORTCUT_NAME).exists());
        assert!(t.join("Other").join(SHORTCUT_NAME).exists());
        assert!(!installed.root.join("builds").exists());
        assert!(profile_dir(&installed.root, DEFAULT_PROFILE).is_dir(), "profiles kept");

        uninstall(&installed, &dirs, false).unwrap();
        assert!(!installed.root.join("profiles").exists() && !installed.root.join("launcher.ini").exists());
        assert!(!installed.root.join("mods").exists(), "mods removed");
        #[cfg(windows)]
        assert!(installed.install_dir.join(EXE_NAME).is_file(), "the exe goes after exit");

        let portable = Layout { mode: Mode::Portable, ..installed };
        assert!(uninstall(&portable, &dirs, true).is_err());
    }

    fn temp(name: &str) -> PathBuf {
        let dir = std::env::temp_dir().join(format!("downpour_launcher_setup_{name}"));
        let _ = fs::remove_dir_all(&dir);
        fs::create_dir_all(&dir).unwrap();
        dir
    }

    #[test]
    #[cfg(not(windows))]
    fn desktop_entry_round_trips() {
        let t = temp("desktop");
        let target = t.join("odd \"dir\" $x").join(EXE_NAME);
        let link = t.join(SHORTCUT_NAME);
        platform::make_shortcut(&link, &target, &t, "Downpour").unwrap();
        let text = fs::read_to_string(&link).unwrap();
        assert!(text.starts_with("[Desktop Entry]\n") && text.contains("Icon=") && text.contains("Categories=Game;"));
        assert!(t.join("downpour.png").is_file());
        assert_eq!(platform::shortcut_target(&link).unwrap(), target);
    }

    #[test]
    fn modes_follow_where_the_launcher_runs() {
        let t = temp("modes");
        let lad = t.join("LocalAppData");
        let downloads = t.join("Downloads");
        fs::create_dir_all(&downloads).unwrap();
        assert_eq!(detect(&downloads, &lad).mode, Mode::Undecided);
        assert_eq!(detect(&downloads, &lad).root, lad.join(APP_DIR));
        fs::create_dir_all(lad.join(APP_DIR)).unwrap();
        assert_eq!(detect(&lad.join(APP_DIR), &lad).mode, Mode::Installed);
        let layout = detect(&downloads, &lad);
        make_portable(&layout).unwrap();
        let portable = detect(&downloads, &lad);
        assert_eq!(portable.mode, Mode::Portable);
        assert_eq!(portable.root, downloads);
        assert!(downloads.join("profiles").join(DEFAULT_PROFILE).join("saves").is_dir());
    }

    #[test]
    fn install_copies_and_makes_shortcuts() {
        let t = temp("install");
        let lad = t.join("LocalAppData");
        let downloads = t.join("Downloads");
        fs::create_dir_all(&downloads).unwrap();
        let exe = downloads.join(EXE_NAME);
        fs::write(&exe, b"MZ launcher stand-in").unwrap();
        let shortcuts = [t.join("Start Menu").join("Programs"), t.join("Desktop")];
        let layout = detect(&downloads, &lad);
        let done = install(&layout, &exe, &shortcuts).unwrap();
        assert_eq!(done.len(), 3, "{done:?}");
        let installed = lad.join(APP_DIR).join(EXE_NAME);
        assert_eq!(fs::read(&installed).unwrap(), b"MZ launcher stand-in");
        for dir in &shortcuts {
            let target = platform::shortcut_target(&dir.join(SHORTCUT_NAME)).unwrap();
            assert!(same_dir(&target, &installed), "{target:?}");
        }
        assert_eq!(detect(&lad.join(APP_DIR), &lad).mode, Mode::Installed);
        // Installing again from the installed copy only refreshes the shortcuts.
        assert_eq!(install(&detect(&lad.join(APP_DIR), &lad), &installed, &shortcuts).unwrap().len(), 2);
    }

    #[test]
    fn profiles_keep_apart() {
        let root = temp("profiles");
        prepare(&Layout { mode: Mode::Undecided, root: root.clone(), install_dir: root.clone(), exe_dir: root.clone() }).unwrap();
        assert_eq!(list_profiles(&root), vec![DEFAULT_PROFILE.to_string()]);
        ensure_profile(&root, "Second run").unwrap();
        assert!(ensure_profile(&root, "../escape").is_err());
        assert!(ensure_profile(&root, "trash").is_err());
        assert_eq!(list_profiles(&root).len(), 2);
        write_setting(&root, "Profile", "Second run").unwrap();
        assert_eq!(active_profile(&root), "Second run");
        let a = game_args(&root, DEFAULT_PROFILE);
        let b = game_args(&root, "Second run");
        assert_eq!(a.len(), 6);
        assert!(a.iter().zip(&b).filter(|(x, y)| x != y).count() == 3, "config, saves and mods all differ");
        fs::write(profile_dir(&root, "Second run").join("saves").join("slot1"), b"x").unwrap();
        let trashed = delete_profile(&root, "Second run").unwrap();
        assert!(trashed.join("saves").join("slot1").is_file(), "deleted profiles are kept in trash");
        assert_eq!(active_profile(&root), DEFAULT_PROFILE);
        assert!(delete_profile(&root, DEFAULT_PROFILE).is_err(), "the last profile stays");
    }
}
