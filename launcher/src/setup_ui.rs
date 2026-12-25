//! The install choice and the profile controls, wired to setup.rs.

use crate::AppWindow;
use crate::setup::{self, Layout, Mode};
use slint::{ComponentHandle, ModelRc, SharedString, VecModel};
use std::path::PathBuf;
use std::rc::Rc;

pub struct Options {
    /// Shortcut folders (tests pass scratch ones; the default is the user's Start Menu and Desktop).
    pub shortcut_dirs: Vec<PathBuf>,
    /// Start the installed copy after installing (off in tests).
    pub relaunch: bool,
}

fn mode_text(layout: &Layout) -> String {
    match layout.mode {
        Mode::Installed => format!("Installed: {}", layout.root.display()),
        Mode::Portable => format!("Portable: {}", layout.root.display()),
        Mode::Undecided => format!("Not installed yet; data in {}", layout.root.display()),
    }
}

fn show_profiles(app: &AppWindow, layout: &Layout) {
    let names: Vec<SharedString> = setup::list_profiles(&layout.root).into_iter().map(Into::into).collect();
    app.set_profiles(ModelRc::new(VecModel::from(names)));
    app.set_profile(setup::active_profile(&layout.root).into());
}

pub fn install(app: &AppWindow, layout: Layout, options: Options) -> Rc<Layout> {
    if let Err(e) = setup::prepare(&layout) {
        app.set_profile_status(format!("data folder: {e}").into());
    }
    let layout = Rc::new(layout);
    app.set_mode_text(mode_text(&layout).into());
    app.set_install_path(layout.install_dir.display().to_string().into());
    app.set_install_shortcut_text(crate::setup::shortcut_text().into());
    app.set_portable_path(layout.exe_dir.display().to_string().into());
    app.set_setup_open(layout.mode == Mode::Undecided);
    show_profiles(app, &layout);

    let (weak, l) = (app.as_weak(), layout.clone());
    let shortcut_dirs = options.shortcut_dirs.clone();
    let relaunch = options.relaunch;
    app.on_do_install(move || {
        let Some(app) = weak.upgrade() else { return };
        let exe = setup::launcher_exe();
        if exe.as_os_str().is_empty() {
            return app.set_setup_status("Could not find the launcher's own file".into());
        }
        match setup::install(&l, &exe, &shortcut_dirs) {
            Ok(done) => {
                crate::logs::note(&l.root, &format!("installed: {}", done.join("; ")));
                app.set_setup_status(done.join("; ").into());
                if relaunch {
                    let installed = l.install_dir.join(setup::EXE_NAME);
                    if std::process::Command::new(&installed).current_dir(&l.install_dir).spawn().is_ok() {
                        let _ = slint::quit_event_loop();
                        return;
                    }
                }
                app.set_mode_text(format!("Installed: {}", l.install_dir.display()).into());
                app.set_setup_open(false);
            }
            Err(e) => app.set_setup_status(format!("Install failed: {e}").into()),
        }
    });

    let (weak, l) = (app.as_weak(), layout.clone());
    app.on_do_portable(move || {
        let Some(app) = weak.upgrade() else { return };
        match setup::make_portable(&l) {
            Ok(()) => {
                crate::logs::note(&l.exe_dir, "made portable");
                // Portable from now on: the next start uses the folder beside the launcher.
                // This session already keeps its data where it began; say so.
                app.set_mode_text(format!("Portable: {} (from the next start)", l.exe_dir.display()).into());
                app.set_setup_open(false);
            }
            Err(e) => app.set_setup_status(format!("Could not make this folder portable: {e}").into()),
        }
    });

    let weak = app.as_weak();
    app.on_setup_later(move || {
        if let Some(app) = weak.upgrade() {
            app.set_setup_open(false);
        }
    });

    let (weak, l) = (app.as_weak(), layout.clone());
    app.on_select_profile(move |name| {
        let Some(app) = weak.upgrade() else { return };
        match setup::write_setting(&l.root, "Profile", &name) {
            Ok(()) => app.set_profile_status("".into()),
            Err(e) => app.set_profile_status(format!("{e}").into()),
        }
        // Each profile has its own settings, mods and achievements.
        crate::tools_ui::refresh(&app, &l.root);
        crate::step3::refresh(&app, &l.root);
    });

    let (weak, l) = (app.as_weak(), layout.clone());
    app.on_new_profile(move |name| {
        let Some(app) = weak.upgrade() else { return };
        let name = name.trim().to_string();
        if setup::list_profiles(&l.root).iter().any(|n| n.eq_ignore_ascii_case(&name)) {
            return app.set_profile_status(format!("\"{name}\" already exists").into());
        }
        match setup::ensure_profile(&l.root, &name).and_then(|_| setup::write_setting(&l.root, "Profile", &name)) {
            Ok(()) => {
                app.set_adding_profile(false);
                app.set_profile_status("".into());
                show_profiles(&app, &l);
            }
            Err(e) => app.set_profile_status(format!("{e}").into()),
        }
    });

    let (weak, l) = (app.as_weak(), layout.clone());
    app.on_delete_profile(move |name| {
        let Some(app) = weak.upgrade() else { return };
        match setup::delete_profile(&l.root, &name) {
            Ok(to) => app.set_profile_status(format!("moved to {}", to.display()).into()),
            Err(e) => app.set_profile_status(format!("{e}").into()),
        }
        show_profiles(&app, &l);
    });

    layout
}
