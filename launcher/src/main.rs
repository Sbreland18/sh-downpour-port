//! DownpourLauncher: launcher, local builder and installer for the Silent Hill:
//! Downpour PC port (CLAUDE.md §11; docs/phase7-launcher.md).
//!
//! Command line (for tests and screenshots):
//!   --step N          open on page N (1 Home, 2 This PC, 3 Your Copy, 4 Build, 5 Settings,
//!                     6 Mods & Tools)
//!   --achievements    open the achievement list
//!   --about           open with the About screen showing
//!   --high-contrast   start in High Contrast
//!   --verify-path P   pick the copy at P on Your Copy and check it at start
//!   --snapshot FILE   write the window to FILE (.bmp) after a moment, then quit
//!   --snapshot-after MS   how long that moment is (1500 ms)
//!   --local-appdata DIR   use DIR in place of %LOCALAPPDATA% (tests: scratch install folders)
//!   --shortcut-dir DIR    make shortcuts in DIR in place of the Start Menu and Desktop (repeatable)
//!   --no-relaunch     after Install, stay in this copy instead of starting the installed one
//!   --choose install|portable|later   press that choice at start (tests)
//!   --start-build MS  press Build MS milliseconds after start (tests)
//!   --steam-vdf FILE  Add to Steam writes FILE in place of Steam's own lists (tests)
//!   --save-logs MS [--logs-to FILE]  press Save All Logs MS milliseconds after start, writing
//!                     FILE in place of a zip on the Desktop (tests)
//!   --add-to-steam MS  press Add to Steam MS milliseconds after start (with --steam-vdf; tests)
//!   --launch          start the game with the active profile and exit (the Steam shortcut)
//!   --uninstall MS [--remove-profiles]  press Uninstall twice MS milliseconds after start (tests)
//!   --check-updates MS  press Check (updates) MS milliseconds after start (tests)
//!   --build-headless COPY   build from COPY with no window into the data folder, then exit (0
//!                     built, 1 a step failed: logs\headless-failure.txt, 2 not a copy)

#![cfg_attr(not(debug_assertions), windows_subsystem = "windows")]

mod achievements;
mod diag;
mod evidence;
mod manifest;
mod settings;
mod setup;
mod setup_ui;
mod pipeline;
mod step3;
mod logs;
mod mods;
mod modules;
mod steam;
mod tools_ui;
mod updates;
mod sounds;
mod step2;

use slint::{ComponentHandle, Image, ModelRc, Rgba8Pixel, SharedPixelBuffer, Timer, TimerMode, VecModel};
use std::{cell::Cell, rc::Rc, time::Duration};

slint::include_modules!();

fn apply_diagnostic(app: &AppWindow) {
    let report = diag::run();
    let rows: Vec<DiagRow> = report
        .rows
        .into_iter()
        .map(|r| DiagRow { label: r.label.into(), value: r.value.into(), level: r.level })
        .collect();
    app.set_diag_rows(ModelRc::new(VecModel::from(rows)));
    app.set_tier_title(report.tier_title.into());
    app.set_tier_body(report.tier_body.into());
    app.set_tier_level(report.tier_level);
}

/// A 256x256 tile of grey noise for the film grain (a fixed seed: the same every run).
fn grain_tile() -> Image {
    let mut buffer = SharedPixelBuffer::<Rgba8Pixel>::new(256, 256);
    let mut seed: u32 = 0x2545_F491;
    for px in buffer.make_mut_slice() {
        seed ^= seed << 13;
        seed ^= seed >> 17;
        seed ^= seed << 5;
        let v = (seed >> 24) as u8;
        *px = Rgba8Pixel { r: v, g: v, b: v, a: 255 };
    }
    Image::from_rgba8(buffer)
}

/// The system's own fixed-width font where Consolas is not one of its fonts (fontconfig's choice).
fn mono_font() -> Option<String> {
    if cfg!(windows) {
        return None;
    }
    let out = std::process::Command::new("fc-match").args(["-f", "%{family[0]}", "monospace"]).output().ok();
    let name = out.filter(|o| o.status.success()).and_then(|o| String::from_utf8(o.stdout).ok()).unwrap_or_default();
    Some(if name.trim().is_empty() { "DejaVu Sans Mono".into() } else { name.trim().to_string() })
}

/// Writes a snapshot as a 32-bit BMP (no image crate needed).
fn write_bmp(path: &str, width: u32, height: u32, rgba: &[u8]) -> std::io::Result<()> {
    let size = 54 + rgba.len() as u32;
    let mut out = Vec::with_capacity(size as usize);
    out.extend_from_slice(b"BM");
    out.extend_from_slice(&size.to_le_bytes());
    out.extend_from_slice(&0u32.to_le_bytes());
    out.extend_from_slice(&54u32.to_le_bytes());
    out.extend_from_slice(&40u32.to_le_bytes());
    out.extend_from_slice(&(width as i32).to_le_bytes());
    out.extend_from_slice(&(-(height as i32)).to_le_bytes()); // top-down
    out.extend_from_slice(&1u16.to_le_bytes());
    out.extend_from_slice(&32u16.to_le_bytes());
    out.extend_from_slice(&[0u8; 24]);
    for px in rgba.chunks_exact(4) {
        out.extend_from_slice(&[px[2], px[1], px[0], 255]);
    }
    std::fs::write(path, out)
}

/// %LOCALAPPDATA% on Windows; elsewhere $XDG_DATA_HOME, else ~/.local/share.
fn local_app_data(given: Option<String>) -> std::path::PathBuf {
    if let Some(dir) = given {
        return dir.into();
    }
    if cfg!(windows) {
        return std::env::var_os("LOCALAPPDATA").map(Into::into).unwrap_or_default();
    }
    std::env::var_os("XDG_DATA_HOME")
        .map(std::path::PathBuf::from)
        .or_else(|| std::env::var_os("HOME").map(|h| std::path::PathBuf::from(h).join(".local").join("share")))
        .unwrap_or_default()
}

fn main() -> Result<(), slint::PlatformError> {
    let args: Vec<String> = std::env::args().collect();
    let arg_value = |name: &str| args.iter().position(|a| a == name).and_then(|i| args.get(i + 1)).cloned();

    if args.iter().any(|a| a == "--launch") {
        let local_app_data = local_app_data(arg_value("--local-appdata"));
        let exe_dir = setup::launcher_dir();
        let layout = setup::detect(&exe_dir, &local_app_data);
        match step3::launch(&layout.root) {
            Ok(text) => {
                logs::note(&layout.root, &text);
                return Ok(());
            }
            Err(e) => logs::note(&layout.root, &format!("--launch: {e}")),
        }
        // Nothing built yet: open the launcher instead.
    }
    if let Some(copy) = arg_value("--build-headless") {
        let local_app_data = local_app_data(arg_value("--local-appdata"));
        let exe_dir = setup::launcher_dir();
        let layout = setup::detect(&exe_dir, &local_app_data);
        let _ = setup::prepare(&layout);
        std::process::exit(step3::headless(&layout.root, copy.as_ref()));
    }
    let app = AppWindow::new()?;
    app.set_version(concat!("v", env!("CARGO_PKG_VERSION")).into());
    app.set_grain(grain_tile());
    apply_diagnostic(&app);
    if let Some(step) = arg_value("--step").and_then(|s| s.parse::<i32>().ok()) {
        app.set_step((step - 1).clamp(0, 5));
    }
    app.set_about_open(args.iter().any(|a| a == "--about"));
    app.global::<Theme>().set_high_contrast(args.iter().any(|a| a == "--high-contrast"));

    let local_app_data = local_app_data(arg_value("--local-appdata"));
    let exe_dir = setup::launcher_dir();
    let mut shortcut_dirs: Vec<std::path::PathBuf> =
        args.windows(2).filter(|w| w[0] == "--shortcut-dir").map(|w| w[1].clone().into()).collect();
    if shortcut_dirs.is_empty() {
        shortcut_dirs = setup::shortcut_dirs();
    }
    let layout = setup_ui::install(
        &app,
        setup::detect(&exe_dir, &local_app_data),
        setup_ui::Options { shortcut_dirs: shortcut_dirs.clone(), relaunch: !args.iter().any(|a| a == "--no-relaunch") },
    );
    match arg_value("--choose").as_deref() {
        Some("install") => app.invoke_do_install(),
        Some("portable") => app.invoke_do_portable(),
        Some("later") => app.invoke_setup_later(),
        _ => {}
    }
    logs::note(&layout.root, &format!("launcher {} started: {}", env!("CARGO_PKG_VERSION"), app.get_mode_text()));
    step3::install(&app, layout.root.clone());
    tools_ui::install(
        &app,
        layout.root.clone(),
        tools_ui::Options {
            steam_vdf: arg_value("--steam-vdf").map(Into::into),
            layout: (*layout).clone(),
            shortcut_dirs,
            logs_target: arg_value("--logs-to").map(Into::into),
        },
    );
    // The look: launcher.ini ReducedMotion / HighContrast / LightMode (--high-contrast forces it on).
    let theme = app.global::<Theme>();
    let ini_on = |key: &str| setup::read_setting(&layout.root, key).is_some_and(|v| v.eq_ignore_ascii_case("on"));
    if let Some(mono) = mono_font() {
        theme.set_mono(mono.into());
    }
    theme.set_reduced_motion(ini_on("ReducedMotion"));
    theme.set_light(ini_on("LightMode"));
    if ini_on("HighContrast") {
        theme.set_high_contrast(true);
    }
    let root = layout.root.clone();
    app.on_look_changed(move |key, on| {
        let _ = setup::write_setting(&root, &key, if on { "on" } else { "off" });
    });
    if args.iter().any(|a| a == "--achievements") {
        app.invoke_show_achievements();
    }
    // UI sounds: on unless launcher.ini says UiSounds = off.
    let sounds_on = setup::read_setting(&layout.root, "UiSounds").is_none_or(|v| !v.eq_ignore_ascii_case("off"));
    sounds::set_enabled(sounds_on);
    app.set_ui_sounds(sounds_on && sounds::AVAILABLE);
    app.set_sounds_available(sounds::AVAILABLE);
    let root = layout.root.clone();
    app.on_ui_sounds_changed(move |on| {
        sounds::set_enabled(on);
        let _ = setup::write_setting(&root, "UiSounds", if on { "on" } else { "off" });
        if on {
            sounds::play(sounds::Sound::Click);
        }
    });
    app.on_play_sound(|which| sounds::play(if which == 1 { sounds::Sound::Page } else { sounds::Sound::Click }));
    let step2 = step2::install(&app, layout.root.clone());
    if let Some(path) = arg_value("--verify-path") {
        step2::pick(&app, &step2, path.into());
    }

    let weak = app.as_weak();
    app.on_refresh_diagnostic(move || {
        if let Some(app) = weak.upgrade() {
            apply_diagnostic(&app);
        }
    });

    // The rain, 30 times a second, and the film grain's offset every third time. Both stand still
    // with Reduced Motion and while the window is minimised.
    let weather_timer = Timer::default();
    let weak = app.as_weak();
    let frame = Cell::new(0u32);
    weather_timer.start(TimerMode::Repeated, Duration::from_millis(33), move || {
        let Some(app) = weak.upgrade() else { return };
        let theme = app.global::<Theme>();
        if theme.get_reduced_motion() || app.window().is_minimized() {
            return;
        }
        let tick = frame.get().wrapping_add(1);
        frame.set(tick);
        // One unit is one fall of the slowest streaks; f32 stays exact enough for hours.
        theme.set_rain((f64::from(tick) * 0.033) as f32);
        if tick % 3 == 0 {
            let n = tick.wrapping_mul(2_654_435_761).wrapping_add(1);
            app.set_grain_x(((n >> 8) % 256) as f32);
            app.set_grain_y(((n >> 16) % 256) as f32);
        }
    });

    // Controllers (XInput): D-pad left/right pick a page, Y the About screen, B back, X re-check.
    let pad_timer = Timer::default();
    let weak = app.as_weak();
    let last = Rc::new(Cell::new(0u16));
    pad_timer.start(TimerMode::Repeated, Duration::from_millis(50), move || {
        let Some(app) = weak.upgrade() else { return };
        let pads = diag::controllers();
        app.set_controller(match pads.len() {
            0 => "no controller".into(),
            1 => format!("controller {} connected", pads[0].slot + 1).into(),
            n => format!("{n} controllers connected").into(),
        });
        let buttons = pads.iter().fold(0u16, |b, p| b | p.buttons);
        let pressed = buttons & !last.get();
        last.set(buttons);
        if pressed & 0xF000 != 0 {
            sounds::play(sounds::Sound::Click);
        }
        if pressed & 0x0008 != 0 {
            app.invoke_next_step();
        }
        if pressed & 0x0004 != 0 {
            app.invoke_previous_step();
        }
        if pressed & 0x8000 != 0 {
            app.set_about_open(!app.get_about_open());
        }
        if pressed & 0x2000 != 0 {
            app.invoke_back();
        }
        if pressed & 0x4000 != 0 {
            apply_diagnostic(&app);
        }
    });

    let build_timer = Timer::default();
    if let Some(ms) = arg_value("--start-build").and_then(|v| v.parse::<u64>().ok()) {
        let weak = app.as_weak();
        build_timer.start(TimerMode::SingleShot, Duration::from_millis(ms), move || {
            if let Some(app) = weak.upgrade() {
                app.invoke_start_build();
            }
        });
    }

    let uninstall_timer = Timer::default();
    if let Some(ms) = arg_value("--uninstall").and_then(|v| v.parse::<u64>().ok()) {
        let weak = app.as_weak();
        let keep = !args.iter().any(|a| a == "--remove-profiles");
        uninstall_timer.start(TimerMode::SingleShot, Duration::from_millis(ms), move || {
            if let Some(app) = weak.upgrade() {
                app.set_keep_profiles(keep);
                app.invoke_uninstall();
            }
        });
    }

    let check_timer = Timer::default();
    if let Some(ms) = arg_value("--check-updates").and_then(|v| v.parse::<u64>().ok()) {
        let weak = app.as_weak();
        check_timer.start(TimerMode::SingleShot, Duration::from_millis(ms), move || {
            if let Some(app) = weak.upgrade() {
                app.invoke_check_updates();
            }
        });
    }
    let logs_timer = Timer::default();
    if let Some(ms) = arg_value("--save-logs").and_then(|v| v.parse::<u64>().ok()) {
        let weak = app.as_weak();
        logs_timer.start(TimerMode::SingleShot, Duration::from_millis(ms), move || {
            if let Some(app) = weak.upgrade() {
                app.invoke_save_logs();
                eprintln!("save logs: {}", app.get_tools_status());
            }
        });
    }
    let steam_timer = Timer::default();
    if let Some(ms) = arg_value("--add-to-steam").and_then(|v| v.parse::<u64>().ok()) {
        let weak = app.as_weak();
        steam_timer.start(TimerMode::SingleShot, Duration::from_millis(ms), move || {
            if let Some(app) = weak.upgrade() {
                app.invoke_add_to_steam();
                eprintln!("add to steam: {}", app.get_tools_status());
            }
        });
    }

    // --size 900x600: the window's size for a picture, in the units of ui/app.slint.
    if let Some((w, h)) = arg_value("--size").and_then(|v| v.split_once('x').and_then(|(w, h)| Some((w.parse::<f32>().ok()?, h.parse::<f32>().ok()?)))) {
        app.window().set_size(slint::LogicalSize::new(w, h));
    }
    let snapshot_timer = Timer::default();
    if let Some(path) = arg_value("--snapshot") {
        let weak = app.as_weak();
        snapshot_timer.start(TimerMode::SingleShot, Duration::from_millis(arg_value("--snapshot-after").and_then(|v| v.parse().ok()).unwrap_or(1500)), move || {
            if let Some(app) = weak.upgrade() {
                match app.window().take_snapshot() {
                    Ok(shot) => {
                        if let Err(e) = write_bmp(&path, shot.width(), shot.height(), shot.as_bytes()) {
                            eprintln!("snapshot: {e}");
                        }
                    }
                    Err(e) => eprintln!("snapshot: {e}"),
                }
                let _ = slint::quit_event_loop();
            }
        });
    }

    app.run()
}
