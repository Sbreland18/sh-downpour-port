//! The Build page: builds the game on this PC from the player's verified copy and this source tree,
//! in the steps of docs/phase0.md (CLAUDE.md §11):
//!
//!  1. Pre-flight: the build tools are found (never installed) and the disk has room.
//!  2. Game files: read straight out of the GOD package or disc image (no intermediate image),
//!     or copied from the folder, into `source/downpour/game`.
//!  3. Unpack: tools/xex_unpack.py (pure Python, every OS) makes default_unpacked.xex, whose
//!     SHA-256 is checked.
//!  4. XenonRecomp, the recompiler, is built once from its submodule.
//!  5. The game's PowerPC code is recompiled to C++ (`recomp/downpour/generated`).
//!  6. The port is configured with CMake (DOWNPOUR_SOURCE_ROOT, DOWNPOUR_RECOMP_ROOT).
//!  7. The port is compiled (Ninja's [n/m]).
//!  8. Shaders: the game's `--prebuild-shaders` fills its shader cache.
//!
//! Every step writes to one log in `<data>\logs`. A step whose result is already there is
//! skipped, so a cancelled or failed build resumes where it stopped.

use crate::evidence::{Candidate, Kind, Partition};
use crate::manifest::{self, GAME};
use sha2::{Digest, Sha256};
use std::collections::HashMap;
use std::fs::{self, File};
use std::io::{self, BufRead, BufReader, Write};
use std::path::{Path, PathBuf};
use std::process::{Child, Command, Stdio};
use std::sync::atomic::{AtomicBool, Ordering};
use std::sync::{Arc, Mutex};

pub const STEPS: [&str; 8] = [
    "Pre-flight checks",
    "Game files",
    "Unpack the executable",
    "Build XenonRecomp",
    "Translate the game's code",
    "Configure the port",
    "Compile the port",
    "Prepare the shaders",
];
/// Rough share of the whole build each step takes, for the overall bar.
const WEIGHTS: [f32; 8] = [1.0, 4.0, 1.0, 4.0, 8.0, 6.0, 70.0, 6.0];

#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum StepState {
    Running,
    Done,
    Skipped,
    Failed,
}

/// What the pipeline reports to whoever shows it.
pub trait Report: Send {
    fn step(&mut self, index: usize, state: StepState, note: &str);
    fn progress(&mut self, index: usize, fraction: f32);
    fn line(&mut self, text: &str);
}

pub fn overall(step: usize, fraction: f32) -> f32 {
    let total: f32 = WEIGHTS.iter().sum();
    let before: f32 = WEIGHTS[..step].iter().sum();
    (before + WEIGHTS[step] * fraction.clamp(0.0, 1.0)) / total
}

/// Room a first build needs (measured 2026-12-24): the disc's files (7.1 GB), the translated code
/// (0.2 GB), XenonRecomp and the compiled port (1.6 GB) and room to spare.
pub const BUILD_SPACE: u64 = 12 << 30;
/// Room a rebuild needs when the game's files are already there.
pub const REBUILD_SPACE: u64 = 4 << 30;

pub struct Paths {
    /// The port's source tree (a checkout of this repository, with its submodules).
    pub source: PathBuf,
    /// This build's folder: `<data>\builds\current`.
    pub work: PathBuf,
    /// The profile whose folders the game uses: `<profile>\config`, `<profile>\saves`.
    pub profile: PathBuf,
    pub logs: PathBuf,
}

impl Paths {
    /// DOWNPOUR_SOURCE_ROOT: `downpour/default_unpacked.xex` and `downpour/game/`.
    pub fn source_root(&self) -> PathBuf {
        self.work.join("source")
    }
    pub fn game_dir(&self) -> PathBuf {
        self.source_root().join(GAME.id).join("game")
    }
    pub fn xex(&self) -> PathBuf {
        self.source_root().join(GAME.id).join(manifest::UNPACKED)
    }
    /// DOWNPOUR_RECOMP_ROOT: `downpour/generated`.
    pub fn recomp_root(&self) -> PathBuf {
        self.work.join("recomp")
    }
    pub fn recomp(&self) -> PathBuf {
        self.recomp_root().join(GAME.id).join("generated")
    }
    pub fn port(&self) -> PathBuf {
        self.work.join("port")
    }
    pub fn runtime_dir(&self) -> PathBuf {
        self.port().join("runtime")
    }
    pub fn game_exe(&self) -> PathBuf {
        self.runtime_dir().join(format!("{}{}", GAME.target, std::env::consts::EXE_SUFFIX))
    }
    pub fn xenonrecomp_exe(&self) -> PathBuf {
        self.work.join("xenonrecomp").join("XenonRecomp").join(format!("XenonRecomp{}", std::env::consts::EXE_SUFFIX))
    }
    pub fn xex_unpack(&self) -> PathBuf {
        self.source.join("tools").join("xex_unpack.py")
    }
    fn built_marker(&self) -> PathBuf {
        self.work.join("build.ok")
    }
    /// Whether a finished build is here.
    pub fn built(&self) -> bool {
        self.game_exe().is_file() && self.built_marker().is_file()
    }
}

/// The build tools, as found.
#[derive(Default, Debug)]
pub struct Tools {
    pub env: HashMap<String, String>,
    pub cmake: Option<PathBuf>,
    pub ninja: Option<PathBuf>,
    pub clang_cl: Option<PathBuf>,
    pub vcvars: Option<PathBuf>,
    pub python: Option<PathBuf>,
    pub problems: Vec<String>,
    pub warnings: Vec<String>,
}

fn find_on_path(env: &HashMap<String, String>, exe: &str) -> Option<PathBuf> {
    let path = env.iter().find(|(k, _)| k.eq_ignore_ascii_case("PATH")).map(|(_, v)| v.clone())?;
    std::env::split_paths(&path).map(|d| d.join(exe)).find(|p| p.is_file())
}

/// Finds Visual Studio's C++ tools (vswhere), takes their environment (vcvars64), and looks
/// for LLVM's clang-cl, CMake, Ninja and Python. Nothing is installed.
pub fn find_tools(source: &Path) -> Tools {
    let mut tools = Tools::default();
    if !cfg!(windows) {
        // Linux (and the Steam Deck): clang / clang++ 18+, CMake, Ninja and Python 3 from the
        // system's packages (docs/phase7-launcher.md, Linux packages), found on PATH.
        tools.env = std::env::vars().collect();
        tools.clang_cl = find_on_path(&tools.env, "clang++");
        tools.cmake = find_on_path(&tools.env, "cmake");
        tools.ninja = find_on_path(&tools.env, "ninja");
        tools.python = find_on_path(&tools.env, "python3");
        if tools.clang_cl.is_none() || find_on_path(&tools.env, "clang").is_none() {
            tools.problems.push("clang and clang++ (18 or newer) were not found: install them with your system's packages".into());
        }
        // SDL needs the headers of X11 or Wayland to make a window.
        let have = |packages: &[&str]| Command::new("pkg-config").arg("--exists").args(packages).status().is_ok_and(|s| s.success());
        if find_on_path(&tools.env, "pkg-config").is_none() {
            tools.problems.push("pkg-config was not found: install it with your system's packages".into());
        } else if !have(&["x11", "xext"]) && !have(&["wayland-client", "xkbcommon"]) {
            tools.problems.push("the development packages of X11 or Wayland were not found (docs/phase7-launcher.md, Linux packages)".into());
        }
        check_common(source, &mut tools);
        return tools;
    }
    let vswhere = PathBuf::from(r"C:\Program Files (x86)\Microsoft Visual Studio\Installer\vswhere.exe");
    let install = Command::new(&vswhere)
        .args(["-latest", "-products", "*", "-requires", "Microsoft.VisualStudio.Component.VC.Tools.x86.x64", "-property", "installationPath"])
        .output()
        .ok()
        .and_then(|o| String::from_utf8(o.stdout).ok())
        .map(|s| s.trim().to_string())
        .filter(|s| !s.is_empty());
    let vcvars = install.map(|i| PathBuf::from(i).join(r"VC\Auxiliary\Build\vcvars64.bat")).filter(|p| p.is_file());
    match &vcvars {
        Some(v) => {
            // `set` after vcvars64: the environment MSVC's tools need (cl, link, the Windows SDK).
            // raw_arg: cmd.exe needs the quotes as written, not escaped the C runtime's way.
            let mut c = Command::new("cmd");
            #[cfg(windows)]
            {
                use std::os::windows::process::CommandExt;
                c.raw_arg(format!("/d /c \"call \"{}\" >nul && set\"", v.display()));
            }
            let out = c.output();
            if let Ok(out) = out {
                for line in String::from_utf8_lossy(&out.stdout).lines() {
                    if let Some((k, v)) = line.split_once('=') {
                        tools.env.insert(k.to_string(), v.to_string());
                    }
                }
            }
            if tools.env.is_empty() {
                tools.problems.push(format!("{} did not run", v.display()));
            }
        }
        None => tools.problems.push(
            "Visual Studio's C++ build tools (\"Desktop development with C++\", with a Windows SDK) were not found: install Visual Studio Build Tools 2022".into(),
        ),
    }
    tools.vcvars = vcvars;
    if tools.env.is_empty() {
        tools.env = std::env::vars().collect();
    }
    // LLVM first on PATH, as the README's build does.
    let llvm = PathBuf::from(r"C:\Program Files\LLVM\bin");
    if llvm.join("clang-cl.exe").is_file() {
        let key = tools.env.keys().find(|k| k.eq_ignore_ascii_case("PATH")).cloned().unwrap_or_else(|| "PATH".into());
        let old = tools.env.get(&key).cloned().unwrap_or_default();
        tools.env.insert(key, format!("{};{old}", llvm.display()));
    }
    tools.clang_cl = find_on_path(&tools.env, "clang-cl.exe");
    tools.cmake = find_on_path(&tools.env, "cmake.exe");
    tools.ninja = find_on_path(&tools.env, "ninja.exe");
    tools.python = find_on_path(&tools.env, "py.exe").or_else(|| find_on_path(&tools.env, "python.exe"));
    if tools.clang_cl.is_none() {
        tools.problems.push("LLVM's clang-cl (18 or newer) was not found: install LLVM for Windows".into());
    }
    check_common(source, &mut tools);
    tools
}

/// The C and C++ compilers CMake is given: clang-cl on Windows (MSVC's headers and libraries),
/// clang / clang++ elsewhere.
fn compilers() -> [&'static str; 2] {
    if cfg!(windows) { ["-DCMAKE_C_COMPILER=clang-cl", "-DCMAKE_CXX_COMPILER=clang-cl"] } else { ["-DCMAKE_C_COMPILER=clang", "-DCMAKE_CXX_COMPILER=clang++"] }
}

/// The first version number in a program's `--version` text, e.g. (18, 1).
fn version_in(text: &str) -> Option<(u32, u32)> {
    text.split(|c: char| c.is_whitespace() || c == '-').find_map(|word| {
        let mut n = word.split('.').map(|p| p.parse::<u32>().ok());
        Some((n.next()??, n.next()??))
    })
}

fn version_of(tool: &Path) -> Option<(u32, u32)> {
    let out = Command::new(tool).arg("--version").output().ok()?;
    version_in(&String::from_utf8_lossy(&out.stdout))
}

/// The checks every OS shares: CMake, Ninja, Python 3 and the source tree's submodules.
fn check_common(source: &Path, tools: &mut Tools) {
    if tools.cmake.is_none() {
        tools.problems.push("CMake (3.25 or newer) was not found".into());
    }
    for (tool, name, needed) in [(&tools.cmake, "CMake", (3, 25)), (&tools.clang_cl, "clang", (18, 0))] {
        if let Some(found) = tool.as_deref().and_then(version_of) {
            if found < needed {
                tools.problems.push(format!("{name} {}.{} is too old: {}.{} or newer is needed", found.0, found.1, needed.0, needed.1));
            }
        }
    }
    if tools.ninja.is_none() {
        tools.problems.push("Ninja was not found".into());
    }
    if tools.python.is_none() {
        tools.problems.push("Python 3 was not found: it unpacks default.xex (tools/xex_unpack.py)".into());
    }
    for sub in ["tools/XenonRecomp/CMakeLists.txt", "tools/XenosRecomp/CMakeLists.txt", "runtime/thirdparty/SDL/CMakeLists.txt", "runtime/thirdparty/FFmpeg/configure", "runtime/thirdparty/imgui/imgui.h"] {
        if !source.join(sub).is_file() {
            tools.problems.push(format!("the source tree has no {sub}: its submodules are missing (git submodule update --init --recursive)"));
        }
    }
    if !source.join("tools").join(GAME.id).join("config.toml").is_file() {
        tools.problems.push(format!("{} is not the port's source tree (no tools/{}/config.toml)", source.display(), GAME.id));
    }
}

struct Runner<'a> {
    report: &'a mut dyn Report,
    log: File,
    cancel: Arc<AtomicBool>,
    child: Arc<Mutex<Option<Child>>>,
}

impl Runner<'_> {
    fn line(&mut self, text: &str) {
        let _ = writeln!(self.log, "{text}");
        self.report.line(text);
    }

    fn cancelled(&self) -> bool {
        self.cancel.load(Ordering::Relaxed)
    }

    /// Runs a command, logging every line. `parse` turns a line into the step's progress.
    fn run(&mut self, step: usize, cmd: &mut Command, parse: &dyn Fn(&str) -> Option<f32>) -> io::Result<()> {
        self.line(&format!("> {:?}", cmd));
        let mut child = cmd.stdout(Stdio::piped()).stderr(Stdio::piped()).stdin(Stdio::null()).spawn()?;
        let (tx, rx) = std::sync::mpsc::channel::<String>();
        let mut readers = Vec::new();
        for pipe in [child.stdout.take().map(|p| Box::new(p) as Box<dyn io::Read + Send>), child.stderr.take().map(|p| Box::new(p) as Box<dyn io::Read + Send>)].into_iter().flatten() {
            let tx = tx.clone();
            readers.push(std::thread::spawn(move || {
                for line in BufReader::new(pipe).split(b'\n').map_while(Result::ok) {
                    let _ = tx.send(String::from_utf8_lossy(&line).trim_end().to_string());
                }
            }));
        }
        drop(tx);
        *self.child.lock().unwrap() = Some(child);
        for line in rx {
            if let Some(f) = parse(&line) {
                self.report.progress(step, f);
            }
            self.line(&line);
        }
        for r in readers {
            let _ = r.join();
        }
        let status = self.child.lock().unwrap().take().map(|mut c| c.wait()).transpose()?;
        if self.cancelled() {
            return Err(io::Error::other("cancelled"));
        }
        match status {
            Some(s) if s.success() => Ok(()),
            Some(s) => Err(io::Error::other(format!("exited with {s}"))),
            None => Err(io::Error::other("the process was stopped")),
        }
    }
}

/// Ninja's "[12/345] ..." lines.
fn ninja_progress(line: &str) -> Option<f32> {
    let rest = line.strip_prefix('[')?;
    let (pair, _) = rest.split_once(']')?;
    let (n, m) = pair.split_once('/')?;
    let (n, m) = (n.trim().parse::<f32>().ok()?, m.trim().parse::<f32>().ok()?);
    (m > 0.0).then(|| n / m)
}

/// The game's "Shader prebuild progress: N of M" lines.
fn prebuild_progress(line: &str) -> Option<f32> {
    let at = line.find("Shader prebuild progress: ")?;
    let rest = &line[at + 26..];
    let (n, m) = rest.split_once(" of ")?;
    let (n, m) = (n.trim().parse::<f32>().ok()?, m.trim().parse::<f32>().ok()?);
    (m > 0.0).then(|| n / m)
}

fn hex(digest: &[u8]) -> String {
    digest.iter().map(|b| format!("{b:02X}")).collect()
}

fn sha256_file(path: &Path) -> io::Result<String> {
    let mut f = File::open(path)?;
    let mut h = Sha256::new();
    let mut buf = vec![0u8; 1 << 20];
    loop {
        let n = io::Read::read(&mut f, &mut buf)?;
        if n == 0 {
            break;
        }
        h.update(&buf[..n]);
    }
    Ok(hex(&h.finalize()))
}

/// Writes the game's files into `source/downpour/game`. Returns whether anything was written.
fn extract(r: &mut Runner, paths: &Paths, copy: &Candidate) -> io::Result<bool> {
    let total = GAME.total_size();
    let mut done = 0u64;
    let dest = paths.game_dir();
    fs::create_dir_all(&dest)?;
    let mut wrote = false;
    let out_path = |rel: &str| -> io::Result<PathBuf> {
        // Paths come from the manifest only, so nothing can land outside `dest`.
        let p = dest.join(rel.split('/').collect::<PathBuf>());
        if let Some(parent) = p.parent() {
            fs::create_dir_all(parent)?;
        }
        Ok(p)
    };
    let mut partition = match copy.kind {
        Kind::Folder => None,
        _ => Some(Partition::open(copy)?),
    };
    let entries = match &mut partition {
        Some(p) => p.entries()?,
        None => Vec::new(),
    };
    for want in GAME.files.iter() {
        let target = out_path(want.path)?;
        if target.metadata().is_ok_and(|m| m.len() == want.size) {
            done += want.size;
            continue;
        }
        r.line(&format!("writing {}", want.path));
        wrote = true;
        let tmp = target.with_extension("partial");
        {
            let mut out = io::BufWriter::new(File::create(&tmp)?);
            match &mut partition {
                Some(p) => {
                    let entry = entries
                        .iter()
                        .find(|e| e.path.eq_ignore_ascii_case(want.path))
                        .ok_or_else(|| io::Error::other(format!("{} is not in the copy", want.path)))?;
                    let mut error = None;
                    let cancel = r.cancel.clone();
                    let ok = p.read_file(entry, |bytes| {
                        if let Err(e) = out.write_all(bytes) {
                            error = Some(e);
                            return false;
                        }
                        done += bytes.len() as u64;
                        r.report.progress(1, done as f32 / total.max(1) as f32);
                        !cancel.load(Ordering::Relaxed)
                    })?;
                    if let Some(e) = error {
                        return Err(e);
                    }
                    if !ok {
                        return Err(io::Error::other("cancelled"));
                    }
                }
                None => {
                    let mut src = File::open(copy.path.join(want.path))?;
                    io::copy(&mut src, &mut out)?;
                    done += want.size;
                    r.report.progress(1, done as f32 / total.max(1) as f32);
                }
            }
            out.flush()?;
        }
        fs::rename(&tmp, &target)?;
    }
    Ok(wrote)
}

/// tools\downpour\config.toml for this build, in the build folder. XenonRecomp joins every path in it
/// to the config's own folder as text (directoryPath + path), so the paths must be relative to
/// it: the switch tables are copied in beside it, and the xex and the output are inside it.
fn write_recomp_config(paths: &Paths) -> io::Result<PathBuf> {
    let tools = paths.source.join("tools").join(GAME.id);
    let text = fs::read_to_string(tools.join("config.toml"))?;
    fs::copy(tools.join("switch_tables.toml"), paths.work.join("switch_tables.toml"))?;
    let mut out = String::new();
    for line in text.lines() {
        let line = match line.split('=').next().unwrap_or("").trim() {
            "file_path" => format!("file_path = \"source/{}/{}\"", GAME.id, manifest::UNPACKED),
            "out_directory_path" => format!("out_directory_path = \"recomp/{}/generated\"", GAME.id),
            "switch_table_file_path" => "switch_table_file_path = \"switch_tables.toml\"".to_string(),
            _ => line.to_string(),
        };
        out.push_str(&line);
        out.push('\n');
    }
    let config = paths.work.join("config.toml");
    fs::write(&config, out)?;
    Ok(config)
}

fn newer(a: &Path, b: &Path) -> bool {
    match (a.metadata().and_then(|m| m.modified()), b.metadata().and_then(|m| m.modified())) {
        (Ok(a), Ok(b)) => a >= b,
        _ => false,
    }
}

/// Runs the whole pipeline for a verified copy. Returns the log's path; Err holds the failing
/// step and why.
pub fn build(paths: &Paths, copy: &Candidate, report: &mut dyn Report, cancel: Arc<AtomicBool>, child: Arc<Mutex<Option<Child>>>) -> Result<PathBuf, (usize, String)> {
    fs::create_dir_all(&paths.work).map_err(|e| (0, e.to_string()))?;
    fs::create_dir_all(&paths.logs).map_err(|e| (0, e.to_string()))?;
    let stamp = std::time::SystemTime::now().duration_since(std::time::UNIX_EPOCH).map_or(0, |d| d.as_secs());
    let log_path = paths.logs.join(format!("build-{stamp}.log"));
    let log = File::create(&log_path).map_err(|e| (0, e.to_string()))?;
    let _ = fs::remove_file(paths.built_marker());
    let mut r = Runner { report, log, cancel, child };
    r.line(&format!("{} launcher build: source {}", GAME.name, paths.source.display()));
    r.line(&format!("  copy: {} ({})", copy.path.display(), copy.kind.name()));

    macro_rules! step {
        ($i:expr, $body:expr) => {{
            if r.cancelled() {
                return Err(($i, "cancelled".into()));
            }
            r.report.step($i, StepState::Running, "");
            r.line(&format!("== {}", STEPS[$i]));
            let result: io::Result<Option<String>> = $body;
            match result {
                Ok(Some(skip)) => r.report.step($i, StepState::Skipped, &skip),
                Ok(None) => {
                    r.report.progress($i, 1.0);
                    r.report.step($i, StepState::Done, "")
                }
                Err(e) => {
                    let why = e.to_string();
                    r.line(&format!("FAILED: {why}"));
                    r.report.step($i, StepState::Failed, &why);
                    return Err(($i, why));
                }
            }
        }};
    }

    let mut tools = find_tools(&paths.source);
    step!(0, {
        for w in &tools.warnings {
            r.line(&format!("warning: {w}"));
        }
        // CMake keeps object paths under 250 characters; a deep build folder runs out of room
        // (seen at 150 characters: XenonRecomp's xxHash objects).
        let depth = paths.work.as_os_str().len();
        if depth > 110 {
            tools.problems.push(format!(
                "the build folder's path is {depth} characters long ({}); keep it under 110 (install, or put the portable launcher in a shorter folder)",
                paths.work.display()
            ));
        }
        if !paths.xex_unpack().is_file() {
            tools.problems.push(format!("the source tree has no {}", paths.xex_unpack().display()));
        }
        // A drive whose free space can't be read is not refused; the copy would fail with its own message.
        let free = crate::diag::free_space(&paths.work).unwrap_or(u64::MAX);
        let need = if paths.xex().is_file() { REBUILD_SPACE } else { BUILD_SPACE };
        if free < need && !paths.game_exe().is_file() {
            tools.problems.push(format!("only {} GB free on the build drive ({} GB needed)", free >> 30, need >> 30));
        }
        if tools.problems.is_empty() { Ok(None) } else { Err(io::Error::other(tools.problems.join("; "))) }
    });
    let env = tools.env.clone();
    let cmake = tools.cmake.clone().unwrap_or_default();
    let cmd = |exe: &Path| {
        let mut c = Command::new(exe);
        c.env_clear().envs(&env);
        #[cfg(windows)]
        {
            use std::os::windows::process::CommandExt;
            c.creation_flags(0x0800_0000); // CREATE_NO_WINDOW
        }
        c
    };

    step!(1, extract(&mut r, paths, copy).map(|wrote| (!wrote).then(|| "already there".to_string())));

    step!(2, {
        let out = paths.xex();
        if out.is_file() && sha256_file(&out).ok().as_deref() == Some(GAME.unpacked_sha256) {
            Ok(Some("already there".into()))
        } else {
            let python = tools.python.clone().unwrap_or_default();
            let mut c = cmd(&python);
            if python.file_stem().is_some_and(|s| s.eq_ignore_ascii_case("py")) {
                c.arg("-3");
            }
            r.run(2, c.arg("-I").arg(paths.xex_unpack()).arg(paths.game_dir().join(manifest::XEX)).arg(&out), &|_| None)
                .and_then(|_| sha256_file(&out))
                .and_then(|h| {
                    if h == GAME.unpacked_sha256 {
                        Ok(None)
                    } else {
                        Err(io::Error::other(format!("{} has SHA-256 {h}, not the one docs/phase0.md records", manifest::UNPACKED)))
                    }
                })
        }
    });

    step!(3, {
        if paths.xenonrecomp_exe().is_file() {
            Ok(Some("already built".into()))
        } else {
            let dir = paths.work.join("xenonrecomp");
            r.run(
                3,
                cmd(&cmake)
                    .arg("-S")
                    .arg(paths.source.join("tools").join("XenonRecomp"))
                    .arg("-B")
                    .arg(&dir)
                    .args(["-G", "Ninja", "-DCMAKE_BUILD_TYPE=Release"])
                    .args(compilers()),
                &|_| None,
            )
            .and_then(|_| r.run(3, cmd(&cmake).arg("--build").arg(&dir).args(["--target", "XenonRecomp"]), &ninja_progress))
            .map(|_| None)
        }
    });

    step!(4, {
        let out = paths.recomp();
        let mapping = out.join("ppc_func_mapping.cpp");
        let tool_dir = paths.source.join("tools").join(GAME.id);
        if mapping.is_file() && newer(&mapping, &tool_dir.join("config.toml")) && newer(&mapping, &tool_dir.join("switch_tables.toml")) && newer(&mapping, &paths.xex()) {
            Ok(Some("already translated".into()))
        } else {
            let _ = fs::remove_dir_all(&out);
            let header = paths.source.join("tools").join("XenonRecomp").join("XenonUtils").join("ppc_context.h");
            fs::create_dir_all(&out)
                .and_then(|_| write_recomp_config(paths))
                .and_then(|config| r.run(4, cmd(&paths.xenonrecomp_exe()).arg(&config).arg(&header).current_dir(paths.source.join("tools")), &|_| None))
                .and_then(|_| if mapping.is_file() { Ok(None) } else { Err(io::Error::other("XenonRecomp wrote no ppc_func_mapping.cpp")) })
        }
    });

    step!(5, {
        let slash = |p: &Path| p.display().to_string().replace('\\', "/");
        r.run(
            5,
            cmd(&cmake)
                .arg("-S")
                .arg(&paths.source)
                .arg("-B")
                .arg(paths.port())
                .args(["-G", "Ninja", "-DCMAKE_BUILD_TYPE=RelWithDebInfo"])
                .args(compilers())
                .arg(format!("-DDOWNPOUR_SOURCE_ROOT={}", slash(&paths.source_root())))
                .arg(format!("-DDOWNPOUR_RECOMP_ROOT={}", slash(&paths.recomp_root()))),
            &|_| None,
        )
        .map(|_| None)
    });

    step!(6, r.run(6, cmd(&cmake).arg("--build").arg(paths.port()), &ninja_progress).map(|_| None));

    step!(7, {
        let (config, saves) = (paths.profile.join("config"), paths.profile.join("saves"));
        fs::create_dir_all(&config)
            .and_then(|_| fs::create_dir_all(&saves))
            .and_then(|_| {
                r.run(
                    7,
                    cmd(&paths.game_exe())
                        .arg(paths.xex())
                        .arg("--game-dir")
                        .arg(paths.game_dir())
                        .arg("--config-dir")
                        .arg(&config)
                        .arg("--save-dir")
                        .arg(&saves)
                        .args(["--mute", "--prebuild-shaders"])
                        .current_dir(paths.runtime_dir()),
                    &prebuild_progress,
                )
            })
            .map(|_| None)
    });

    // The upscaler modules' files, kept so the Tools page can take them away and put them back.
    if let Err(e) = crate::modules::capture(&paths.runtime_dir(), &paths.work) {
        r.line(&format!("warning: modules not kept: {e}"));
    }
    let _ = fs::write(paths.built_marker(), format!("source = {}\ncopy = {}\nfinished = {stamp}\n", paths.source.display(), copy.path.display()));
    r.line("Build finished.");
    Ok(log_path)
}

/// Starts the game with a profile's folders (setup::game_args), logging to `log`. The caller
/// assembles the profile's active-mods folder first (mods::assemble).
pub fn launch(paths: &Paths, profile_args: &[String], log: &Path) -> io::Result<Child> {
    Command::new(paths.game_exe())
        .arg(paths.xex())
        .arg("--game-dir")
        .arg(paths.game_dir())
        .args(profile_args)
        .arg("--log")
        .arg(log)
        .current_dir(paths.runtime_dir())
        .spawn()
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn progress_lines() {
        assert_eq!(ninja_progress("[12/48] Building CXX object x.obj"), Some(0.25));
        assert_eq!(ninja_progress("[not a count]"), None);
        assert_eq!(ninja_progress("-- Configuring done"), None);
        assert_eq!(prebuild_progress("[   3.2238] [GPU   ] INFO  Shader prebuild progress: 106 of 424"), Some(0.25));
        assert_eq!(prebuild_progress("Shader prebuild: 108 pixel shaders"), None);
    }

    #[test]
    fn overall_share() {
        assert_eq!(overall(0, 0.0), 0.0);
        assert!((overall(7, 1.0) - 1.0).abs() < 1e-6);
        assert!(overall(6, 0.5) > overall(5, 1.0));
    }

    #[test]
    fn the_recompiler_config_points_inside_the_build_folder() {
        let source = PathBuf::from(env!("CARGO_MANIFEST_DIR")).join("..");
        let work = std::env::temp_dir().join("downpour_launcher_pipeline_config");
        let _ = fs::remove_dir_all(&work);
        fs::create_dir_all(&work).unwrap();
        let paths = Paths { source: source.clone(), work: work.clone(), profile: work.join("p"), logs: work.join("logs") };
        let text = fs::read_to_string(write_recomp_config(&paths).unwrap()).unwrap();
        for want in [
            "file_path = \"source/downpour/default_unpacked.xex\"",
            "out_directory_path = \"recomp/downpour/generated\"",
            "switch_table_file_path = \"switch_tables.toml\"",
        ] {
            assert!(text.contains(want), "{want}");
        }
        assert!(work.join("switch_tables.toml").is_file());
        assert_eq!(work.join("source").join("downpour").join("default_unpacked.xex"), paths.xex());
        assert_eq!(work.join("recomp").join("downpour").join("generated"), paths.recomp());
        let settings = text.lines().filter(|l| !l.trim_start().starts_with('#'));
        assert!(settings.clone().all(|l| !l.contains("../")), "no path into the repository's own folders");
        // Everything else is kept.
        let original = fs::read_to_string(source.join("tools").join("downpour").join("config.toml")).unwrap();
        assert_eq!(text.lines().count(), original.lines().count());
        assert!(!paths.built());
    }

    #[test]
    fn versions() {
        assert_eq!(version_in("cmake version 3.28.3\n"), Some((3, 28)));
        assert_eq!(version_in("Ubuntu clang version 18.1.3 (1ubuntu1)\nTarget: x86_64"), Some((18, 1)));
        assert_eq!(version_in("cmake version 4.1.0-rc2"), Some((4, 1)));
        assert_eq!(version_in("no number"), None);
        assert!(crate::diag::free_space(&std::env::temp_dir().join("not").join("here")).is_some_and(|b| b > 0));
    }

    #[test]
    fn this_pc_has_the_tools() {
        let source = PathBuf::from(env!("CARGO_MANIFEST_DIR")).join("..");
        let tools = find_tools(&source);
        eprintln!("{:?} {:?} {:?} {:?} {:?} problems {:?}", tools.vcvars, tools.clang_cl, tools.cmake, tools.ninja, tools.python, tools.problems);
        if std::env::var_os("DOWNPOUR_COPY").is_some() {
            assert!(tools.problems.is_empty(), "{:?}", tools.problems);
        }
    }
}
