//! Home and Build: the game's status, the build of the checked copy (on a worker
//! thread with step and overall progress, the log tail and cancel), and Play. The steps
//! themselves are in pipeline.rs.

use crate::evidence::{self, Candidate};
use crate::manifest::GAME;
use crate::pipeline::{self, Paths, Report, StepState};
use crate::setup;
use crate::{AchRow, AppWindow, BuildStep};
use slint::{ComponentHandle, Model, ModelRc, SharedString, VecModel, Weak};
use std::path::{Path, PathBuf};
use std::process::Child;
use std::rc::Rc;
use std::sync::atomic::{AtomicBool, Ordering};
use std::sync::{Arc, Mutex};

/// The source tree: launcher.ini `Source`, else the checkout the launcher runs from
/// (`launcher/target/...` when built from source), else the launcher's own clone.
pub fn source_tree(root: &Path) -> PathBuf {
    if let Some(source) = setup::read_setting(root, "Source") {
        return PathBuf::from(source);
    }
    setup::launcher_dir().ancestors().find(|d| is_source(d)).map_or_else(|| crate::updates::managed_source(root), Path::to_path_buf)
}

/// Whether `dir` is the port's source tree.
pub fn is_source(dir: &Path) -> bool {
    dir.join("tools").join(GAME.id).join("config.toml").is_file() && dir.join("CMakeLists.txt").is_file()
}

pub fn paths(root: &Path) -> Paths {
    let profile = setup::active_profile(root);
    Paths { source: source_tree(root), work: root.join("builds").join("current"), profile: setup::profile_dir(root, &profile), logs: root.join("logs") }
}

/// The verified copy remembered in launcher.ini (Your Copy writes it), if it is still there and
/// still the game.
pub fn remembered_copy(root: &Path) -> Option<Candidate> {
    let path = setup::read_setting(root, crate::step2::COPY_KEY)?;
    evidence::classify(Path::new(&path)).filter(|c| c.known)
}

/// The built game's achievements and the active profile's unlocks (achievements.rs).
pub fn achievements(p: &Paths) -> Option<crate::achievements::Summary> {
    if !p.built() {
        return None;
    }
    crate::achievements::load(&p.xex(), GAME.title_id, &p.profile.join("saves"))
}

/// A FILETIME (100 ns since 1601, UTC) as a date.
fn date(filetime: u64) -> String {
    let days = (filetime / 10_000_000).saturating_sub(11_644_473_600) / 86_400;
    // Civil from days (Howard Hinnant's algorithm), days since 1970-01-01.
    let z = days as i64 + 719_468;
    let era = z.div_euclid(146_097);
    let doe = z - era * 146_097;
    let yoe = (doe - doe / 1460 + doe / 36_524 - doe / 146_096) / 365;
    let doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    let mp = (5 * doy + 2) / 153;
    let d = doy - (153 * mp + 2) / 5 + 1;
    let m = if mp < 10 { mp + 3 } else { mp - 9 };
    let y = yoe + era * 400 + if m <= 2 { 1 } else { 0 };
    format!("{y:04}-{m:02}-{d:02}")
}

fn show_achievements(app: &AppWindow, root: &Path) {
    let Some(s) = achievements(&paths(root)) else { return };
    let rows: Vec<AchRow> = s
        .list
        .iter()
        .map(|a| AchRow {
            name: a.name.clone().into(),
            desc: (if a.unlocked != 0 || a.locked_desc.is_empty() { &a.unlocked_desc } else { &a.locked_desc }).clone().into(),
            score: a.gamerscore as i32,
            earned: a.unlocked != 0,
            when: if a.unlocked != 0 { date(a.unlocked).into() } else { "".into() },
        })
        .collect();
    app.set_ach_summary(
        format!("{} of {} earned · {} of {} G · profile \"{}\"", s.earned(), s.list.len(), s.earned_score(), s.total_score(), setup::active_profile(root)).into(),
    );
    app.set_ach_rows(ModelRc::new(VecModel::from(rows)));
    app.set_ach_open(true);
}

struct UiReport {
    weak: Weak<AppWindow>,
    last_progress: std::time::Instant,
}

impl Report for UiReport {
    fn step(&mut self, index: usize, state: StepState, note: &str) {
        let (weak, note) = (self.weak.clone(), SharedString::from(note));
        let _ = slint::invoke_from_event_loop(move || {
            let Some(app) = weak.upgrade() else { return };
            let steps = app.get_build_steps();
            if let Some(mut s) = steps.row_data(index) {
                s.state = match state {
                    StepState::Running => 1,
                    StepState::Done => 2,
                    StepState::Skipped => 3,
                    StepState::Failed => 4,
                };
                s.note = note;
                if matches!(state, StepState::Done | StepState::Skipped) {
                    s.progress = 1.0;
                }
                steps.set_row_data(index, s);
            }
            if matches!(state, StepState::Done | StepState::Skipped) {
                app.set_build_progress(pipeline::overall(index, 1.0));
            }
        });
    }

    fn progress(&mut self, index: usize, fraction: f32) {
        if self.last_progress.elapsed().as_millis() < 100 && fraction < 1.0 {
            return;
        }
        self.last_progress = std::time::Instant::now();
        let weak = self.weak.clone();
        let _ = slint::invoke_from_event_loop(move || {
            let Some(app) = weak.upgrade() else { return };
            let steps = app.get_build_steps();
            if let Some(mut s) = steps.row_data(index) {
                s.progress = fraction;
                steps.set_row_data(index, s);
            }
            app.set_build_progress(pipeline::overall(index, fraction));
        });
    }

    fn line(&mut self, text: &str) {
        let (weak, text) = (self.weak.clone(), SharedString::from(text.chars().take(240).collect::<String>()));
        let _ = slint::invoke_from_event_loop(move || {
            let Some(app) = weak.upgrade() else { return };
            let model = app.get_build_log();
            if let Some(vec) = model.as_any().downcast_ref::<VecModel<SharedString>>() {
                vec.push(text);
                while vec.row_count() > 14 {
                    vec.remove(0);
                }
            }
        });
    }
}

fn reset_steps(app: &AppWindow, built: bool) {
    let steps: Vec<BuildStep> = pipeline::STEPS
        .iter()
        .map(|name| BuildStep { name: (*name).into(), state: if built { 2 } else { 0 }, progress: if built { 1.0 } else { 0.0 }, note: "".into() })
        .collect();
    app.set_build_steps(ModelRc::new(VecModel::from(steps)));
    app.set_build_log(ModelRc::new(VecModel::<SharedString>::default()));
    app.set_build_progress(if built { 1.0 } else { 0.0 });
}

/// Home's status, the achievement count and the Build page.
pub fn refresh(app: &AppWindow, root: &Path) {
    let p = paths(root);
    let copy = remembered_copy(root);
    let (built, building) = (p.built(), app.get_building());
    let (status, text, detail) = if building {
        (2, "Building", "The Build page shows each step.".to_string())
    } else if built {
        (3, "Ready to play", format!("Play starts it with the profile \"{}\".", setup::active_profile(root)))
    } else if let Some(c) = &copy {
        (1, "Ready to build", format!("{} checked: {}", c.kind.name(), c.path.display()))
    } else {
        (0, "Needs your copy", "Add your own disc image, Games on Demand package or extracted folder.".to_string())
    };
    app.set_game_status(status);
    app.set_game_status_text(text.into());
    app.set_game_detail(detail.into());
    let s = achievements(&p);
    app.set_has_achievements(s.is_some());
    app.set_score_progress(s.as_ref().map_or(0.0, |s| s.earned_score() as f32 / s.total_score().max(1) as f32));
    app.set_score_text(match &s {
        Some(s) => format!("{} of {} achievements · {} of {} G", s.earned(), s.list.len(), s.earned_score(), s.total_score()).into(),
        None => "Achievements appear once the game is built".into(),
    });
    let have_source = is_source(&p.source);
    app.set_need_source(!have_source);
    app.set_build_source(if have_source { p.source.display().to_string() } else { "not here yet".to_string() }.into());
    app.set_build_copy(copy.as_ref().map(|c| format!("{} ({})", c.path.display(), c.kind.name())).unwrap_or_default().into());
    if !building {
        reset_steps(app, false);
        app.set_build_status(if copy.is_none() {
            "Check your copy on the Your Copy page first.".into()
        } else if !have_source {
            "Get the port's source first: it is downloaded from GitHub with Git, then its pinned SDKs.".into()
        } else {
            "Ready to build. Most of the time goes on compiling: minutes on a fast PC, longer with fewer cores.".into()
        });
    }
}

pub fn install(app: &AppWindow, root: PathBuf) {
    let root = Rc::new(root);
    let cancel = Arc::new(AtomicBool::new(false));
    let child: Arc<Mutex<Option<Child>>> = Arc::default();
    refresh(app, &root);

    let (weak, r, c, ch) = (app.as_weak(), root.clone(), cancel.clone(), child.clone());
    app.on_start_build(move || {
        let Some(app) = weak.upgrade() else { return };
        if app.get_building() {
            return;
        }
        let Some(copy) = remembered_copy(&r) else {
            app.set_build_status("Check your copy on the Your Copy page first.".into());
            return;
        };
        if !is_source(&paths(&r).source) {
            refresh(&app, &r);
            return;
        }
        reset_steps(&app, false);
        app.set_building(true);
        crate::logs::note(&r, "build started");
        app.set_build_status("Building...".into());
        refresh(&app, &r);
        c.store(false, Ordering::Relaxed);
        let paths = paths(&r);
        let (weak, cancel, child) = (app.as_weak(), c.clone(), ch.clone());
        let root_copy: PathBuf = (*r).clone();
        std::thread::spawn(move || {
            let mut report = UiReport { weak: weak.clone(), last_progress: std::time::Instant::now() };
            let result = pipeline::build(&paths, &copy, &mut report, cancel, child);
            let _ = slint::invoke_from_event_loop(move || {
                let Some(app) = weak.upgrade() else { return };
                app.set_building(false);
                crate::tools_ui::apply_saved_modules(&root_copy);
                crate::tools_ui::refresh(&app, &root_copy);
                refresh(&app, &root_copy);
                let text = match result {
                    Ok(log) => format!("Built. Log: {}", log.display()),
                    Err((step, why)) => format!("{} failed: {why}", pipeline::STEPS[step]),
                };
                crate::logs::note(&root_copy, &text);
                app.set_build_status(text.into());
            });
        });
    });

    let (c, ch) = (cancel.clone(), child.clone());
    app.on_cancel_build(move || {
        c.store(true, Ordering::Relaxed);
        if let Some(child) = ch.lock().unwrap().as_mut() {
            let _ = child.kill();
        }
    });

    let (weak, r) = (app.as_weak(), root.clone());
    app.on_launch_game(move || {
        let Some(app) = weak.upgrade() else { return };
        let text = match launch(&r) {
            Ok(text) => text,
            Err(e) => format!("Could not start the game: {e}"),
        };
        crate::logs::note(&r, &text);
        app.set_home_status(text.clone().into());
        app.set_build_status(text.into());
    });

    let (weak, r) = (app.as_weak(), root.clone());
    app.on_show_achievements(move || {
        if let Some(app) = weak.upgrade() {
            show_achievements(&app, &r);
        }
    });
    let weak = app.as_weak();
    app.on_close_achievements(move || {
        if let Some(app) = weak.upgrade() {
            app.set_ach_open(false);
        }
    });

    let weak = app.as_weak();
    app.on_refresh_build(move || {
        if let Some(app) = weak.upgrade() {
            refresh(&app, &root);
        }
    });
}

/// Starts the game with the active profile: its active-mods folder made afresh (the profile's
/// mods in load order), its config and save folders, and a log in `<data>\logs`.
pub fn launch(root: &Path) -> std::io::Result<String> {
    let p = paths(root);
    if !p.built() {
        return Err(std::io::Error::other("it is not built yet"));
    }
    let profile = setup::active_profile(root);
    let dir = setup::profile_dir(root, &profile);
    let files = crate::mods::assemble(&dir.join("active-mods"), root, &dir)?;
    let mods = crate::mods::active(&dir, root);
    let stamp = std::time::SystemTime::now().duration_since(std::time::UNIX_EPOCH).map_or(0, |d| d.as_secs());
    let log = root.join("logs").join(format!("{}-{stamp}.log", GAME.id));
    pipeline::launch(&p, &setup::game_args(root, &profile), &log)?;
    Ok(format!("Started with profile \"{profile}\" ({} mods, {files} mod files). Log: {}", mods.len(), log.display()))
}

/// `--build-headless`: the same build with no window, for tests. Progress goes to the log.
/// 0 built, 1 a step failed (logs\headless-failure.txt), 2 not a copy of the game.
pub fn headless(root: &Path, copy_path: &Path) -> i32 {
    struct Quiet;
    impl Report for Quiet {
        fn step(&mut self, _: usize, _: StepState, _: &str) {}
        fn progress(&mut self, _: usize, _: f32) {}
        fn line(&mut self, _: &str) {}
    }
    let Some(copy) = evidence::classify(copy_path).filter(|c| c.known) else { return 2 };
    match pipeline::build(&paths(root), &copy, &mut Quiet, Arc::default(), Arc::default()) {
        Ok(_) => 0,
        Err((step, why)) => {
            let _ = std::fs::write(root.join("logs").join("headless-failure.txt"), format!("{}: {why}\n", pipeline::STEPS[step]));
            1
        }
    }
}
