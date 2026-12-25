//! Your Copy's wiring: the search, Browse, verification on a worker thread with progress, and the
//! free-space check. The copy that passed is remembered in launcher.ini (`Copy`). The reading
//! and checking are in evidence.rs.

use crate::evidence::{self, Candidate, FileState, Kind};
use crate::manifest::GAME;
use crate::{AppWindow, DiagRow, EvidenceItem, diag, pipeline, step3};
use slint::{ComponentHandle, ModelRc, SharedString, VecModel, Weak};
use std::cell::RefCell;
use std::path::PathBuf;
use std::rc::Rc;
use std::sync::Arc;
use std::sync::atomic::{AtomicBool, Ordering};
use std::time::{Duration, Instant};

thread_local! {
    /// Step 2's state, on the UI thread; worker threads reach it through invoke_from_event_loop.
    static STATE: RefCell<Option<Rc<RefCell<State>>>> = const { RefCell::new(None) };
}

fn ui_state() -> Option<Rc<RefCell<State>>> {
    STATE.with(|s| s.borrow().clone())
}

pub struct State {
    candidates: Vec<Candidate>,
    cancel: Arc<AtomicBool>,
    /// Where the launcher keeps its builds (the install or portable folder).
    pub data_dir: PathBuf,
}

/// launcher.ini's key for the verified copy.
pub const COPY_KEY: &str = "Copy";

fn size_text(bytes: u64) -> String {
    format!("{:.2} GB", bytes as f64 / (1u64 << 30) as f64)
}

pub fn search_roots() -> Vec<PathBuf> {
    let Some(home) = std::env::var_os("USERPROFILE").map(PathBuf::from) else { return Vec::new() };
    let mut roots: Vec<PathBuf> = ["Downloads", "Desktop", "Documents"].iter().map(|d| home.join(d)).collect();
    // Desktop and Documents moved into OneDrive.
    if let Some(one) = std::env::var_os("OneDrive").map(PathBuf::from) {
        roots.extend(["Desktop", "Documents"].iter().map(|d| one.join(d)));
    }
    roots.retain(|r| r.is_dir());
    roots
}

fn show_candidates(app: &AppWindow, list: &[Candidate]) {
    let items: Vec<EvidenceItem> = list
        .iter()
        .map(|c| EvidenceItem {
            title: if c.known { "Downpour" } else { "Another game" }.into(),
            kind: c.kind.name().into(),
            path: c.path.display().to_string().into(),
            size: size_text(c.size).into(),
            known: c.known,
        })
        .collect();
    app.set_evidence(ModelRc::new(VecModel::from(items)));
}

fn show_disk(app: &AppWindow, state: &State) {
    let need = if step3::paths(&state.data_dir).xex().is_file() { pipeline::REBUILD_SPACE } else { pipeline::BUILD_SPACE };
    let (text, level) = match diag::free_space(&state.data_dir) {
        Some(free) if free >= need => {
            (format!("Disk: {} free on the build drive ({} needed): enough", size_text(free), size_text(need)), 0)
        }
        Some(free) => (format!("Disk: only {} free on the build drive; a build needs about {}", size_text(free), size_text(need)), 2),
        None => ("Disk: free space could not be read".into(), 1),
    };
    app.set_disk_text(text.into());
    app.set_disk_level(level);
}

fn start_scan(app: &AppWindow, state: &Rc<RefCell<State>>) {
    app.set_scanning(true);
    let weak = app.as_weak();
    let _ = state;
    let roots = search_roots();
    std::thread::spawn(move || {
        let found = evidence::scan(&roots, 5);
        let _ = slint::invoke_from_event_loop(move || {
            let (Some(app), Some(state)) = (weak.upgrade(), ui_state()) else { return };
            let mut state = state.borrow_mut();
            // Keep anything the player browsed to.
            for c in found {
                if !state.candidates.iter().any(|k| k.path == c.path) {
                    state.candidates.push(c);
                }
            }
            show_candidates(&app, &state.candidates);
            show_disk(&app, &state);
            app.set_scanning(false);
        });
    });
}

fn add_picked(app: &AppWindow, state: &Rc<RefCell<State>>, picked: Option<PathBuf>) {
    let Some(path) = picked else { return };
    let Some(candidate) = evidence::classify(&path) else {
        app.set_verify_level(2);
        app.set_verify_status(format!("{}: not a GOD package, .iso or folder with default.xex", path.display()).into());
        return;
    };
    let index = {
        let mut s = state.borrow_mut();
        let index = match s.candidates.iter().position(|c| c.path == candidate.path) {
            Some(i) => i,
            None => {
                s.candidates.push(candidate);
                s.candidates.len() - 1
            }
        };
        show_candidates(app, &s.candidates);
        index
    };
    app.set_selected_evidence(index as i32);
    start_verify(app, state, index);
}

fn file_rows(verdict: &evidence::Verdict) -> Vec<DiagRow> {
    verdict
        .files
        .iter()
        .map(|f| {
            let (value, level) = match f.state {
                FileState::Match => ("SHA-256 matches", 0),
                FileState::Missing => ("missing", 2),
                FileState::WrongSize => ("wrong size", 2),
                FileState::WrongHash => ("SHA-256 differs: damaged or a different version", 2),
            };
            DiagRow { label: f.path.into(), value: value.into(), level }
        })
        .collect()
}

fn start_verify(app: &AppWindow, state: &Rc<RefCell<State>>, index: usize) {
    let Some(candidate) = state.borrow().candidates.get(index).cloned() else { return };
    if !candidate.known {
        app.set_verify_level(2);
        app.set_verify_rows(ModelRc::default());
        app.set_verify_status(format!("{}: its default.xex is not {}'s (retail, title {})", candidate.path.display(), GAME.name, GAME.title_id).into());
        return;
    }
    let cancel = Arc::new(AtomicBool::new(false));
    state.borrow_mut().cancel = cancel.clone();
    app.set_verifying(true);
    app.set_verify_level(-1);
    app.set_verify_progress(0.0);
    app.set_verify_rows(ModelRc::default());
    app.set_verify_status(format!("opening the {}...", candidate.kind.name()).into());

    let weak: Weak<AppWindow> = app.as_weak();
    std::thread::spawn(move || {
        let start = Instant::now();
        let mut last = Instant::now();
        let progress_weak = weak.clone();
        let mut progress = |done: u64, total: u64, file: &str| {
            if last.elapsed() >= Duration::from_millis(100) {
                last = Instant::now();
                let fraction = done as f32 / total.max(1) as f32;
                let text: SharedString = format!("{file}  {}%", (fraction * 100.0) as u32).into();
                let weak = progress_weak.clone();
                let _ = slint::invoke_from_event_loop(move || {
                    if let Some(app) = weak.upgrade() {
                        app.set_verify_progress(fraction);
                        app.set_verify_status(text);
                    }
                });
            }
            !cancel.load(Ordering::Relaxed)
        };
        let verdict = evidence::verify(&candidate, &mut progress);
        let seconds = start.elapsed().as_secs_f64();
        let _ = slint::invoke_from_event_loop(move || {
            let (Some(app), Some(state)) = (weak.upgrade(), ui_state()) else { return };
            app.set_verifying(false);
            app.set_verify_rows(ModelRc::new(VecModel::from(file_rows(&verdict))));
            let (status, level) = if verdict.ok() {
                // Remembered for the build (and the next start).
                let root = state.borrow().data_dir.clone();
                let _ = crate::setup::write_setting(&root, COPY_KEY, &candidate.path.display().to_string());
                step3::refresh(&app, &root);
                let via = if candidate.kind == Kind::Folder { "" } else { ", read in place" };
                (format!("all {} files match, {:.1} s{via}. Ready to build.", GAME.files.len(), seconds), 0)
            } else if verdict.cancelled {
                ("cancelled".to_string(), 1)
            } else if let Some(error) = &verdict.error {
                (error.clone(), 2)
            } else {
                let bad = verdict.files.iter().filter(|f| f.state != FileState::Match).count();
                (format!("{bad} of {} files do not match: the copy is damaged or incomplete", GAME.files.len()), 2)
            };
            app.set_verify_progress(if level == 0 { 1.0 } else { app.get_verify_progress() });
            app.set_verify_status(status.into());
            app.set_verify_level(level);
        });
    });
}

pub fn install(app: &AppWindow, data_dir: PathBuf) -> Rc<RefCell<State>> {
    let state = Rc::new(RefCell::new(State { candidates: Vec::new(), cancel: Arc::default(), data_dir }));
    STATE.with(|s| *s.borrow_mut() = Some(state.clone()));
    show_disk(app, &state.borrow());
    app.set_verify_status("pick your copy to check it".into());

    let (weak, s) = (app.as_weak(), state.clone());
    app.on_scan(move || {
        if let Some(app) = weak.upgrade() {
            start_scan(&app, &s);
            show_disk(&app, &s.borrow());
        }
    });
    let (weak, s) = (app.as_weak(), state.clone());
    app.on_browse_folder(move || {
        if let Some(app) = weak.upgrade() {
            let picked = rfd::FileDialog::new().set_title("Your copy of Silent Hill: Downpour: its folder").pick_folder();
            add_picked(&app, &s, picked);
        }
    });
    let (weak, s) = (app.as_weak(), state.clone());
    app.on_browse_file(move || {
        if let Some(app) = weak.upgrade() {
            let picked = rfd::FileDialog::new()
                .set_title("Your copy of Silent Hill: Downpour: a disc image or a GOD package's header file")
                .add_filter("Disc image", &["iso"])
                .add_filter("Any file (GOD header)", &["*"])
                .pick_file();
            add_picked(&app, &s, picked);
        }
    });
    let (weak, s) = (app.as_weak(), state.clone());
    app.on_verify(move |index| {
        if let Some(app) = weak.upgrade() {
            start_verify(&app, &s, index as usize);
        }
    });
    let s = state.clone();
    app.on_cancel_verify(move || s.borrow().cancel.store(true, Ordering::Relaxed));

    start_scan(app, &state);
    state
}

/// For --verify-path: picks that copy and checks it at start.
pub fn pick(app: &AppWindow, state: &Rc<RefCell<State>>, path: PathBuf) {
    add_picked(app, state, Some(path));
}
