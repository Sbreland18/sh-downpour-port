//! The Mods & Tools page: upscaler modules, the DLSS 5 slot, the mod list (with files dropped on
//! the window, drag-to-reorder load order), updates, Add to Steam and Save All Logs; and the
//! Settings page's settings.

use crate::modules::{self, MODULES};
use crate::updates::{self, Channel};
use crate::manifest::GAME;
use crate::{AppWindow, ModRow, ModuleRow, SettingRow, diag, logs, mods, settings, setup, steam, step3};
use std::cell::RefCell;
use slint::{ComponentHandle, ModelRc, VecModel};
use std::path::{Path, PathBuf};
use std::rc::Rc;

pub struct Options {
    /// Test switch --steam-vdf: this file in place of Steam's own shortcuts.vdf files.
    pub steam_vdf: Option<PathBuf>,
    pub layout: setup::Layout,
    pub shortcut_dirs: Vec<PathBuf>,
    /// Test switch --logs-to: Save All Logs writes this file in place of one on the Desktop.
    pub logs_target: Option<PathBuf>,
}

thread_local! {
    /// The last update check's target (tag or branch), for the Update button.
    static UPDATE_TARGET: RefCell<Option<String>> = const { RefCell::new(None) };
}

fn channel(root: &Path) -> Channel {
    Channel::parse(&setup::read_setting(root, "Channel").unwrap_or_default())
}

fn show_update_state(app: &AppWindow, root: &Path) {
    let source = step3::source_tree(root);
    let managed = updates::is_managed(root, &source);
    app.set_channel_index(if channel(root) == Channel::Nightly { 1 } else { 0 });
    if !step3::is_source(&source) && !updates::managed_source(root).exists() {
        app.set_update_action_text("Get source".into());
    } else {
        app.set_update_action_text("".into());
    }
    if app.get_update_text().is_empty() {
        app.set_update_text(
            if !step3::is_source(&source) {
                "the port's source is not here yet".to_string()
            } else if managed {
                format!("source: the launcher's own clone ({})", updates::remote(root))
            } else {
                format!("source: {} (updated with git, not here)", source.display())
            }
                .into(),
        );
    }
}

/// Runs `work` on a thread, then `done` with its result on the UI thread.
fn in_background<T: Send + 'static>(app: &AppWindow, work: impl FnOnce() -> T + Send + 'static, done: impl FnOnce(&AppWindow, T) + Send + 'static) {
    app.set_update_busy(true);
    let weak = app.as_weak();
    std::thread::spawn(move || {
        let result = work();
        let _ = weak.upgrade_in_event_loop(move |app| {
            app.set_update_busy(false);
            done(&app, result);
        });
    });
}

fn game_dir(root: &Path) -> PathBuf {
    step3::paths(root).port().join("runtime")
}

fn setting_on(root: &Path, key: &str) -> bool {
    setup::read_setting(root, key).is_none_or(|v| !v.eq_ignore_ascii_case("off"))
}

/// After a build (which puts every module's files beside the game), takes away the modules
/// the player turned off (launcher.ini Module_<id> = off).
pub fn apply_saved_modules(root: &Path) {
    let (game, build) = (game_dir(root), step3::paths(root).work);
    for m in &MODULES {
        if !setting_on(root, &format!("Module_{}", m.id)) {
            let _ = modules::set(&game, &build, m, false);
        }
    }
}

/// The active profile's folder, where its mods.txt and config are.
fn profile(root: &Path) -> PathBuf {
    setup::profile_dir(root, &setup::active_profile(root))
}

/// The mod rows: active mods in load order, then the rest by name.
fn mod_order(root: &Path) -> Vec<(String, bool)> {
    let active = mods::active(&profile(root), root);
    let mut rows: Vec<(String, bool)> = active.iter().map(|n| (n.clone(), true)).collect();
    rows.extend(mods::list_library(root).into_iter().filter(|n| !active.contains(n)).map(|n| (n, false)));
    rows
}

fn save_order(root: &Path, rows: &[(String, bool)]) -> std::io::Result<()> {
    let names: Vec<String> = rows.iter().filter(|r| r.1).map(|r| r.0.clone()).collect();
    mods::save_active(&profile(root), &names)
}

/// Moves row `i` by `delta` places among the active mods (the load order).
pub fn reorder(rows: &mut Vec<(String, bool)>, i: usize, delta: i32) {
    let active = rows.iter().filter(|r| r.1).count();
    if i >= active || delta == 0 {
        return;
    }
    let j = (i as i64 + delta as i64).clamp(0, active as i64 - 1) as usize;
    let row = rows.remove(i);
    rows.insert(j, row);
}

fn refresh_settings(app: &AppWindow, root: &Path) {
    let config = profile(root).join("config");
    let settings = settings::rows();
    let rows: Vec<SettingRow> = settings
        .iter()
        .enumerate()
        .map(|(i, s)| {
            let value = settings::read(&config, s);
            let options: Vec<slint::SharedString> = s.options.iter().map(|o| settings::shown(o).into()).collect();
            let index = s.options.iter().position(|o| o.eq_ignore_ascii_case(&value));
            // A value of the file's own that the list lacks is shown as it is.
            let (options, index) = match index {
                Some(n) => (options, n as i32),
                None => {
                    let mut o = options;
                    o.push(value.into());
                    let n = o.len() as i32 - 1;
                    (o, n)
                }
            };
            SettingRow {
                group: s.group.into(),
                first: i == 0 || settings[i - 1].group != s.group,
                label: s.label.into(),
                options: ModelRc::new(VecModel::from(options)),
                index,
            }
        })
        .collect();
    app.set_setting_rows(ModelRc::new(VecModel::from(rows)));
}

pub fn refresh(app: &AppWindow, root: &Path) {
    let game = game_dir(root);
    let build = step3::paths(root).work;
    let rows: Vec<ModuleRow> = MODULES
        .iter()
        .map(|m| ModuleRow { name: m.name.into(), available: modules::available(&build, m), on: modules::present(&game, m) })
        .collect();
    app.set_module_rows(ModelRc::new(VecModel::from(rows)));
    let n = modules::dlss5_count(&game);
    app.set_dlss5_text(
        if n == 0 { "empty (your own authorised NVIDIA files only)".into() } else { format!("{n} files of yours").into() },
    );
    let rows: Vec<ModRow> = mod_order(root).into_iter().map(|(name, active)| ModRow { name: name.into(), active }).collect();
    app.set_mod_rows(ModelRc::new(VecModel::from(rows)));
    refresh_settings(app, root);
}

fn add_mod(app: &AppWindow, root: &Path, path: &Path) {
    match mods::add(root, path) {
        Ok(name) => {
            // A new mod starts active, last in the order.
            let mut rows = mod_order(root);
            if let Some(r) = rows.iter_mut().find(|r| r.0 == name) {
                r.1 = true;
            }
            rows.sort_by_key(|r| !r.1);
            let _ = save_order(root, &rows);
            app.set_tools_status(format!("added mod \"{name}\"").into());
        }
        Err(e) => app.set_tools_status(format!("{}: {e}", path.display()).into()),
    }
    refresh(app, root);
}

fn diagnostic_text(root: &Path) -> String {
    let report = diag::run();
    let mut text = format!("{} launcher {}\n{}\n{}\n\n", GAME.name, env!("CARGO_PKG_VERSION"), report.tier_title, report.tier_body);
    for r in report.rows {
        text.push_str(&format!("{}: {}\n", r.label, r.value));
    }
    text.push_str(&format!("\nData folder: {}\nActive profile: {}\nProfiles: {:?}\n", root.display(), setup::active_profile(root), setup::list_profiles(root)));
    let game = game_dir(root);
    for m in &MODULES {
        text.push_str(&format!("Module {}: {}\n", m.id, if modules::present(&game, m) { "on" } else { "off" }));
    }
    text.push_str(&format!("DLSS 5 slot files: {}\n", modules::dlss5_count(&game)));
    text.push_str(&format!("Mods (load order): {:?}\n", mod_order(root)));
    text
}

pub fn install(app: &AppWindow, root: PathBuf, options: Options) {
    let root = Rc::new(root);
    refresh(app, &root);
    app.set_steam_found(options.steam_vdf.is_some() || !steam::shortcut_files().is_empty());
    show_update_state(app, &root);
    app.set_can_uninstall(options.layout.mode == setup::Mode::Installed);

    let r = root.clone();
    app.on_channel_changed(move |i| {
        let _ = setup::write_setting(&r, "Channel", if i == 1 { "nightly" } else { "stable" });
    });

    let (weak, r) = (app.as_weak(), root.clone());
    app.on_check_updates(move || {
        let Some(app) = weak.upgrade() else { return };
        let (root_t, root_ui) = ((*r).clone(), (*r).clone());
        let ch = channel(&r);
        app.set_update_text(format!("checking {}...", ch.name()).into());
        in_background(
            &app,
            move || updates::check(&root_t, &step3::source_tree(&root_t), ch),
            move |app, result| {
                let managed = updates::is_managed(&root_ui, &step3::source_tree(&root_ui));
                match result {
                    Err(e) => {
                        app.set_update_text(e.into());
                        app.set_changelog("".into());
                    }
                    Ok(c) => {
                        let text = match &c.target {
                            None => format!("{}: no release yet (no v* tag); now at {}", ch.name(), c.current),
                            Some((t, h)) if c.up_to_date() => format!("{}: up to date at {t} ({h})", ch.name()),
                            Some((t, h)) if !c.known => format!("{}: {t} is at {h}; now at {} (this checkout is updated with git: its changes are listed once fetched)", ch.name(), c.current),
                            Some((t, h)) => format!("{}: {} new commits to {t} ({h}); now at {}", ch.name(), c.changelog.len(), c.current),
                        };
                        app.set_update_text(text.into());
                        app.set_changelog(c.changelog.join("\n").into());
                        // Update checks out the target's exact commit (the one the changelog ends at).
                        let name = c.target.as_ref().filter(|_| !c.changelog.is_empty()).map(|t| t.0.clone());
                        app.set_update_action_text(match (&name, managed) {
                            (Some(t), true) => format!("Update to {t}").into(),
                            _ => "".into(),
                        });
                        UPDATE_TARGET.with(|u| *u.borrow_mut() = name.map(|_| c.commit.clone()));
                    }
                }
            },
        );
    });

    let (weak, r) = (app.as_weak(), root.clone());
    app.on_update_action(move || {
        let Some(app) = weak.upgrade() else { return };
        let (root_t, root_ui) = ((*r).clone(), (*r).clone());
        let target = UPDATE_TARGET.with(|u| u.borrow().clone());
        let getting = target.is_none();
        app.set_update_text(if getting { "cloning the source and its submodules...".into() } else { "updating the source...".into() });
        in_background(
            &app,
            move || -> Result<String, String> {
                let source = updates::managed_source(&root_t);
                match &target {
                    None => {
                        updates::get_source(&root_t, &updates::remote(&root_t))?;
                    }
                    Some(t) => updates::apply(&root_t, &source, t)?,
                }
                let sdks = updates::fetch_sdks(&source)?;
                let log = root_t.join("logs").join("update.log");
                let _ = std::fs::write(&log, &sdks);
                Ok(match &target {
                    None => "source ready; SDKs fetched. The Build page builds from it.".into(),
                    Some(t) => format!("source now at {}; SDKs fetched. Rebuild on the Build page to play it.", &t[..t.len().min(10)]),
                })
            },
            move |app, result| {
                app.set_update_text(match result {
                    Ok(t) => t.into(),
                    Err(e) => e.into(),
                });
                app.set_changelog("".into());
                UPDATE_TARGET.with(|u| *u.borrow_mut() = None);
                show_update_state(app, &root_ui);
                step3::refresh(app, &root_ui);
            },
        );
    });

    let (weak, layout, dirs) = (app.as_weak(), options.layout.clone(), options.shortcut_dirs.clone());
    app.on_uninstall(move || {
        let Some(app) = weak.upgrade() else { return };
        app.set_uninstall_armed(false);
        match setup::uninstall(&layout, &dirs, app.get_keep_profiles()) {
            Ok(done) => {
                let tail = match setup::remove_after_exit(&layout) {
                    Ok(()) => "The launcher closes now and removes itself.".to_string(),
                    Err(e) => format!("The launcher could not schedule its own removal ({e}); delete {} by hand.", layout.install_dir.display()),
                };
                eprintln!("uninstall: {}; {tail}", done.join("; "));
                app.set_tools_status(format!("Uninstalled ({}). {tail}", done.join("; ")).into());
                let weak = app.as_weak();
                slint::Timer::single_shot(std::time::Duration::from_millis(2500), move || {
                    if let Some(app) = weak.upgrade() {
                        let _ = app.hide();
                    }
                    let _ = slint::quit_event_loop();
                });
            }
            Err(e) => app.set_tools_status(format!("Uninstall: {e}").into()),
        }
    });

    let (weak, r) = (app.as_weak(), root.clone());
    app.on_set_module(move |i, on| {
        let Some(app) = weak.upgrade() else { return };
        let m = &MODULES[i as usize];
        let result = modules::set(&game_dir(&r), &step3::paths(&r).work, m, on);
        let _ = setup::write_setting(&r, &format!("Module_{}", m.id), if on { "on" } else { "off" });
        app.set_tools_status(match result {
            Ok(n) => format!("{}: {} ({n} files)", m.name, if on { "on" } else { "off" }).into(),
            Err(e) => format!("{}: {e}", m.name).into(),
        });
        refresh(&app, &r);
    });

    let (weak, r) = (app.as_weak(), root.clone());
    app.on_dlss5_pick(move || {
        let Some(app) = weak.upgrade() else { return };
        let Some(dir) = rfd::FileDialog::new().set_title("Folder with your own DLSS 5 files (from your authorised NVIDIA SDK)").pick_folder() else { return };
        app.set_tools_status(match modules::fill_dlss5(&game_dir(&r), &dir) {
            Ok(n) => format!("DLSS 5 slot: {n} files copied; the game uses them with graphics.ini Dlss5 = on on a GeForce RTX 50").into(),
            Err(e) => format!("DLSS 5 slot: {e}").into(),
        });
        refresh(&app, &r);
    });

    let (weak, r) = (app.as_weak(), root.clone());
    app.on_dlss5_clear(move || {
        let Some(app) = weak.upgrade() else { return };
        app.set_tools_status(match modules::clear_dlss5(&game_dir(&r)) {
            Ok(()) => "DLSS 5 slot emptied".into(),
            Err(e) => format!("DLSS 5 slot: {e}").into(),
        });
        refresh(&app, &r);
    });

    let (weak, r) = (app.as_weak(), root.clone());
    app.on_mod_toggle(move |i, on| {
        let Some(app) = weak.upgrade() else { return };
        let mut rows = mod_order(&r);
        if let Some(row) = rows.get_mut(i as usize) {
            row.1 = on;
        }
        // Active ones keep their order; a newly active one goes last among them.
        rows.sort_by_key(|row| !row.1);
        let _ = save_order(&r, &rows);
        refresh(&app, &r);
    });

    // The arrows move one place; dragging a row's handle moves it as far as it was dragged.
    let (weak, r) = (app.as_weak(), root.clone());
    app.on_mod_move(move |i, delta| {
        let Some(app) = weak.upgrade() else { return };
        let mut rows = mod_order(&r);
        reorder(&mut rows, i as usize, delta);
        let _ = save_order(&r, &rows);
        refresh(&app, &r);
    });

    let (weak, r) = (app.as_weak(), root.clone());
    app.on_mod_remove(move |i| {
        let Some(app) = weak.upgrade() else { return };
        let rows = mod_order(&r);
        if let Some(name) = rows.get(i as usize).map(|row| row.0.clone()) {
            app.set_tools_status(match mods::remove(&r, &name) {
                Ok(()) => format!("\"{name}\" moved to the trash folder").into(),
                Err(e) => format!("{e}").into(),
            });
            let rest: Vec<(String, bool)> = rows.into_iter().filter(|row| row.0 != name).collect();
            let _ = save_order(&r, &rest);
        }
        refresh(&app, &r);
    });

    let (weak, r) = (app.as_weak(), root.clone());
    app.on_set_setting(move |i, value| {
        let Some(app) = weak.upgrade() else { return };
        let Some(s) = settings::rows().get(i as usize).copied() else { return };
        app.set_settings_status(match settings::write(&profile(&r).join("config"), s, settings::option_of(s, &value)) {
            Ok(()) => format!("{}: {value}. Used from the game's next start.", s.label).into(),
            Err(e) => format!("{}: {e}", s.label).into(),
        });
        refresh_settings(&app, &r);
    });

    let (weak, r) = (app.as_weak(), root.clone());
    app.on_mod_add_folder(move || {
        let Some(app) = weak.upgrade() else { return };
        if let Some(dir) = rfd::FileDialog::new().set_title("A mod folder").pick_folder() {
            add_mod(&app, &r, &dir);
        }
    });

    let (weak, r) = (app.as_weak(), root.clone());
    app.on_mod_add_zip(move || {
        let Some(app) = weak.upgrade() else { return };
        if let Some(file) = rfd::FileDialog::new().set_title("A mod .zip").add_filter("Zip", &["zip"]).pick_file() {
            add_mod(&app, &r, &file);
        }
    });

    // Files dropped on the window: folders and .zip files become mods.
    {
        use slint::winit_030::{EventResult, WinitWindowAccessor, winit::event::WindowEvent};
        let (weak, r) = (app.as_weak(), root.clone());
        app.window().on_winit_window_event(move |_, event| {
            // A soft click for each left-button press (silent when UI sounds are off).
            if let WindowEvent::MouseInput { state: slint::winit_030::winit::event::ElementState::Pressed, button: slint::winit_030::winit::event::MouseButton::Left, .. } = event {
                crate::sounds::play(crate::sounds::Sound::Click);
            }
            if let WindowEvent::DroppedFile(path) = event {
                if let Some(app) = weak.upgrade() {
                    app.set_step(5);
                    add_mod(&app, &r, path);
                }
            }
            EventResult::Propagate
        });
    }

    let (weak, r, vdf_override) = (app.as_weak(), root.clone(), options.steam_vdf.clone());
    app.on_add_to_steam(move || {
        let Some(app) = weak.upgrade() else { return };
        let files = match &vdf_override {
            Some(f) => vec![f.clone()],
            None => {
                if steam::steam_running() {
                    app.set_tools_status("Close Steam first: it rewrites its shortcut list when it exits.".into());
                    return;
                }
                steam::shortcut_files()
            }
        };
        let launcher = setup::launcher_exe();
        let icon = match setup::write_icon(&r) {
            Ok(icon) => icon,
            Err(e) => return app.set_tools_status(format!("Steam icon: {e}").into()),
        };
        let mut done = Vec::new();
        for vdf in &files {
            match steam::add_to(vdf, &launcher, &icon) {
                Ok(backup) => done.push(match backup {
                    Some(b) => format!("{} (old list kept as {})", vdf.display(), b.file_name().unwrap_or_default().to_string_lossy()),
                    None => vdf.display().to_string(),
                }),
                Err(e) => done.push(format!("{}: {e}", vdf.display())),
            }
        }
        let text = format!("Added to Steam: {}", done.join("; "));
        logs::note(&r, &text);
        app.set_tools_status(text.into());
    });

    let (weak, r, logs_target) = (app.as_weak(), root.clone(), options.logs_target.clone());
    app.on_save_logs(move || {
        let Some(app) = weak.upgrade() else { return };
        let out = logs_target.clone().unwrap_or_else(|| logs::default_target(&r));
        logs::note(&r, &format!("Save All Logs to {}", out.display()));
        app.set_tools_status(match logs::bundle(&out, &r, &game_dir(&r), &diagnostic_text(&r)) {
            Ok(n) => format!("Saved {n} files to {}", out.display()).into(),
            Err(e) => format!("Save All Logs: {e}").into(),
        });
    });
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn load_order_drags_within_the_active_mods() {
        let rows = |v: &[(&str, bool)]| v.iter().map(|(n, a)| (n.to_string(), *a)).collect::<Vec<_>>();
        let mut r = rows(&[("a", true), ("b", true), ("c", true), ("off", false)]);
        reorder(&mut r, 0, 2);
        assert_eq!(r, rows(&[("b", true), ("c", true), ("a", true), ("off", false)]));
        // Dragged past the end of the active ones: it stops last among them.
        reorder(&mut r, 0, 9);
        assert_eq!(r, rows(&[("c", true), ("a", true), ("b", true), ("off", false)]));
        reorder(&mut r, 2, -5);
        assert_eq!(r, rows(&[("b", true), ("c", true), ("a", true), ("off", false)]));
        // An inactive one has no place in the order.
        reorder(&mut r, 3, -1);
        assert_eq!(r[3].0, "off");
    }
}
