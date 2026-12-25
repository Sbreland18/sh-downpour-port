//! Stable / Nightly update channels (CLAUDE.md §11).
//!
//! Updates are to the port's source, which the launcher builds (the Build page); no binaries are
//! downloaded. The launcher keeps its own clone in `<data>\source`:
//! * **Nightly** is the remote's `main` branch.
//! * **Stable** is the highest `v*` release tag.
//! The changelog shown is the list of commits between the current source and the channel's
//! target. Update checks the target out (with submodules), fetches the pinned SDKs
//! (tools/fetch_sdks.py), and leaves Rebuild to the player.
//!
//! A source tree that is not the launcher's own clone (a developer's checkout, launcher.ini
//! `Source`) can be checked but is never changed: update it with git. Its check is read-only:
//! `git ls-remote` asks the remote for its tags and branch (nothing is fetched into it), and
//! the changelog is listed only when the target's commits are already in that checkout.
//!
//! Nightly's branch is launcher.ini `NightlyBranch` (default `main`).

use std::path::{Path, PathBuf};
use std::process::Command;

pub const DEFAULT_REMOTE: &str = "https://github.com/Sbreland18/sh-downpour-port.git";

#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum Channel {
    Stable,
    Nightly,
}

impl Channel {
    pub fn parse(text: &str) -> Channel {
        if text.eq_ignore_ascii_case("nightly") { Channel::Nightly } else { Channel::Stable }
    }
    pub fn name(self) -> &'static str {
        match self {
            Channel::Stable => "Stable",
            Channel::Nightly => "Nightly",
        }
    }
}

pub fn managed_source(root: &Path) -> PathBuf {
    root.join("source")
}

pub fn remote(root: &Path) -> String {
    crate::setup::read_setting(root, "Remote").unwrap_or_else(|| DEFAULT_REMOTE.to_string())
}

#[cfg(windows)]
fn hide(cmd: &mut Command) {
    use std::os::windows::process::CommandExt;
    cmd.creation_flags(0x0800_0000); // CREATE_NO_WINDOW
}
#[cfg(not(windows))]
fn hide(_: &mut Command) {}

/// Runs git in `dir`; Ok(stdout) or Err(stderr).
pub fn git(dir: &Path, args: &[&str]) -> Result<String, String> {
    let mut cmd = Command::new("git");
    cmd.arg("-C").arg(dir).args(args);
    hide(&mut cmd);
    let out = cmd.output().map_err(|e| format!("git could not be started ({e}); updates need Git for Windows"))?;
    if out.status.success() {
        Ok(String::from_utf8_lossy(&out.stdout).trim().to_string())
    } else {
        Err(format!("git {}: {}", args.join(" "), String::from_utf8_lossy(&out.stderr).trim()))
    }
}

#[derive(Debug, Clone)]
pub struct Check {
    /// The source's commit: short hash and subject.
    pub current: String,
    /// The channel's target (tag or branch name) and its commit, if there is one.
    pub target: Option<(String, String)>,
    /// Commits between them, newest first ("hash subject").
    pub changelog: Vec<String>,
    /// The target's full commit, which Update checks out.
    pub commit: String,
    /// Whether the changelog could be listed (false: a developer checkout that does not
    /// have the target's commits yet; it is not fetched into).
    pub known: bool,
}

impl Check {
    pub fn up_to_date(&self) -> bool {
        self.target.is_some() && self.known && self.changelog.is_empty()
    }
}

/// A release tag's version (`v1.10.0` → [1, 10, 0]), for ordering; None if not `v<numbers>`.
pub fn version_of(tag: &str) -> Option<Vec<u64>> {
    tag.strip_prefix('v')?.split('.').map(|p| p.parse().ok()).collect()
}

/// From `git ls-remote --tags --heads` output: Stable's highest `v*` tag or Nightly's
/// branch, with its commit (an annotated tag's peeled `^{}` commit).
pub fn pick_target(ls_remote: &str, channel: Channel, branch: &str) -> Option<(String, String)> {
    let refs: Vec<(&str, &str)> = ls_remote.lines().filter_map(|l| l.split_once('\t')).map(|(h, r)| (h.trim(), r.trim())).collect();
    match channel {
        Channel::Nightly => refs.iter().find(|(_, r)| *r == format!("refs/heads/{branch}")).map(|(h, _)| (branch.to_string(), h.to_string())),
        Channel::Stable => {
            let tag = refs
                .iter()
                .filter_map(|(_, r)| r.strip_prefix("refs/tags/").filter(|t| !t.ends_with("^{}")))
                .filter_map(|t| version_of(t).map(|v| (v, t)))
                .max()?
                .1;
            let peeled = format!("refs/tags/{tag}^{{}}");
            let plain = format!("refs/tags/{tag}");
            let hash = refs.iter().find(|(_, r)| *r == peeled).or_else(|| refs.iter().find(|(_, r)| *r == plain))?.0;
            Some((tag.to_string(), hash.to_string()))
        }
    }
}

/// Compares the source with the channel's target. The launcher's own clone is fetched
/// first; any other checkout is only asked about (read-only, see the module notes).
pub fn check(root: &Path, source: &Path, channel: Channel) -> Result<Check, String> {
    let branch = crate::setup::read_setting(root, "NightlyBranch").unwrap_or_else(|| "main".into());
    let current = git(source, &["log", "-1", "--format=%h %s"])?;
    if !is_managed(root, source) {
        let refs = git(source, &["ls-remote", "--tags", "--heads", &remote(root)])?;
        let Some((name, commit)) = pick_target(&refs, channel, &branch) else {
            return Ok(Check { current, target: None, changelog: Vec::new(), commit: String::new(), known: true });
        };
        let short: String = commit.chars().take(7).collect();
        let known = git(source, &["cat-file", "-e", &format!("{commit}^{{commit}}")]).is_ok();
        let changelog = if known {
            git(source, &["log", "--format=%h %s", "--max-count=200", &format!("HEAD..{commit}")])?.lines().map(str::to_string).collect()
        } else {
            Vec::new()
        };
        return Ok(Check { current, target: Some((name, short)), changelog, commit, known });
    }
    git(source, &["fetch", "--tags", "--force", "--quiet", "origin"])?;
    let target = match channel {
        Channel::Nightly => Some(format!("origin/{branch}")),
        Channel::Stable => git(source, &["tag", "--list", "v*", "--sort=-v:refname"])?.lines().next().map(str::to_string),
    };
    let Some(target) = target else { return Ok(Check { current, target: None, changelog: Vec::new(), commit: String::new(), known: true }) };
    let hash = git(source, &["rev-parse", "--short", &format!("{target}^{{commit}}")])?;
    let commit = git(source, &["rev-parse", &format!("{target}^{{commit}}")])?;
    let range = format!("HEAD..{target}");
    let log = git(source, &["log", "--format=%h %s", "--max-count=200", &range])?;
    Ok(Check { current, target: Some((target, hash)), changelog: log.lines().map(str::to_string).collect(), commit, known: true })
}

/// Whether `source` is the launcher's own clone (the only kind Update changes).
pub fn is_managed(root: &Path, source: &Path) -> bool {
    match (managed_source(root).canonicalize(), source.canonicalize()) {
        (Ok(a), Ok(b)) => a == b,
        _ => false,
    }
}

/// Clones the remote into `<data>\source` with its submodules. Returns git's output.
pub fn get_source(root: &Path, remote: &str) -> Result<String, String> {
    let dest = managed_source(root);
    if dest.join(".git").exists() {
        return Err(format!("{} already exists", dest.display()));
    }
    let dest_text = dest.to_string_lossy().to_string();
    let out = git(root, &["clone", "--recurse-submodules", "--shallow-submodules", remote, &dest_text])?;
    crate::setup::write_setting(root, "Source", &dest_text).map_err(|e| e.to_string())?;
    Ok(out)
}

/// Checks out the channel's target in the launcher's own clone, with submodules.
pub fn apply(root: &Path, source: &Path, target: &str) -> Result<(), String> {
    if !is_managed(root, source) {
        return Err("this source is a developer checkout; update it with git".into());
    }
    if !git(source, &["status", "--porcelain", "--untracked-files=no"])?.is_empty() {
        return Err("the source has local changes; nothing was changed".into());
    }
    git(source, &["checkout", "--quiet", "--detach", target])?;
    git(source, &["submodule", "update", "--init", "--recursive", "--quiet"])?;
    Ok(())
}

/// Runs tools/fetch_sdks.py in the source (pinned, checksummed SDK downloads).
pub fn fetch_sdks(source: &Path) -> Result<String, String> {
    let script = source.join("tools").join("fetch_sdks.py");
    if !script.is_file() {
        return Ok("no tools/fetch_sdks.py in this source".into());
    }
    let mut last = String::new();
    for py in if cfg!(windows) { ["py", "python"] } else { ["python3", "python"] } {
        let mut cmd = Command::new(py);
        cmd.arg("-I").arg(&script).current_dir(source);
        hide(&mut cmd);
        match cmd.output() {
            Ok(out) if out.status.success() => return Ok(String::from_utf8_lossy(&out.stdout).to_string()),
            Ok(out) => return Err(format!("fetch_sdks.py: {}", String::from_utf8_lossy(&out.stderr).trim())),
            Err(e) => last = e.to_string(),
        }
    }
    Err(format!("Python could not be started ({last})"))
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::fs;

    fn commit(repo: &Path, file: &str, message: &str) {
        fs::write(repo.join(file), message).unwrap();
        git(repo, &["add", file]).unwrap();
        git(repo, &["-c", "user.name=t", "-c", "user.email=t@t", "commit", "--quiet", "-m", message]).unwrap();
    }

    /// The real thing against the real remote (network; by hand): DOWNPOUR_UPDATE_TEST_DIR is
    /// an empty scratch folder. Clones with submodules, steps back two commits, checks
    /// Nightly and updates to it. No SDK downloads.
    #[test]
    #[ignore]
    fn real_remote() {
        let Some(dir) = std::env::var_os("DOWNPOUR_UPDATE_TEST_DIR") else { return };
        let root = PathBuf::from(dir);
        let started = std::time::Instant::now();
        get_source(&root, DEFAULT_REMOTE).unwrap();
        println!("clone with submodules: {:.0} s", started.elapsed().as_secs_f32());
        let source = managed_source(&root);
        for sub in ["tools/XenonRecomp", "tools/XenosRecomp", "runtime/thirdparty/SDL"] {
            assert!(source.join(sub).join(".git").exists(), "{sub} not checked out");
        }
        git(&source, &["checkout", "--quiet", "--detach", "HEAD~2"]).unwrap();
        let c = check(&root, &source, Channel::Nightly).unwrap();
        println!("{c:?}");
        assert_eq!(c.changelog.len(), 2);
        let stable = check(&root, &source, Channel::Stable).unwrap();
        println!("stable: {:?}", stable.target);
        let started = std::time::Instant::now();
        apply(&root, &source, "origin/main").unwrap();
        println!("apply with submodules: {:.0} s", started.elapsed().as_secs_f32());
        assert!(check(&root, &source, Channel::Nightly).unwrap().up_to_date());
    }

    #[test]
    fn release_tags_in_version_order() {
        let ls = "aaa\trefs/heads/main\nbbb\trefs/heads/nightly\nccc\trefs/tags/v0.2.0\nddd\trefs/tags/v0.10.0\neee\trefs/tags/v0.10.0^{}\nfff\trefs/tags/build-7\n";
        assert_eq!(pick_target(ls, Channel::Stable, "main"), Some(("v0.10.0".into(), "eee".into())), "peeled commit");
        assert_eq!(pick_target(ls, Channel::Nightly, "main"), Some(("main".into(), "aaa".into())));
        assert_eq!(pick_target(ls, Channel::Nightly, "nightly"), Some(("nightly".into(), "bbb".into())));
        assert_eq!(pick_target("aaa\trefs/heads/main\n", Channel::Stable, "main"), None);
        assert_eq!(version_of("v1.2.3"), Some(vec![1, 2, 3]));
        assert_eq!(version_of("build-7"), None);
    }

    #[test]
    fn channels_changelog_and_apply() {
        let t = std::env::temp_dir().join("downpour_launcher_updates");
        let _ = fs::remove_dir_all(&t);
        let upstream = t.join("upstream");
        fs::create_dir_all(&upstream).unwrap();
        git(&upstream, &["init", "--quiet", "--initial-branch=main"]).unwrap();
        commit(&upstream, "a.txt", "first");

        // The launcher's own clone, made while upstream has one commit.
        let root = t.join("data");
        fs::create_dir_all(&root).unwrap();
        get_source(&root, &upstream.to_string_lossy()).unwrap();
        let source = managed_source(&root);
        assert!(is_managed(&root, &source));
        assert_eq!(crate::setup::read_setting(&root, "Source").as_deref(), Some(source.to_string_lossy().as_ref()));

        // No release yet: Stable has no target.
        assert!(check(&root, &source, Channel::Stable).unwrap().target.is_none());

        commit(&upstream, "a.txt", "second");
        git(&upstream, &["tag", "v0.2.0"]).unwrap();
        commit(&upstream, "a.txt", "third");
        git(&upstream, &["tag", "v0.10.0"]).unwrap();
        commit(&upstream, "a.txt", "fourth, nightly only");

        let stable = check(&root, &source, Channel::Stable).unwrap();
        assert_eq!(stable.target.as_ref().unwrap().0, "v0.10.0", "version order, not text order");
        assert_eq!(stable.changelog.len(), 2);
        let nightly = check(&root, &source, Channel::Nightly).unwrap();
        assert_eq!(nightly.changelog.len(), 3);
        assert!(nightly.changelog[0].ends_with("fourth, nightly only"));

        apply(&root, &source, "v0.10.0").unwrap();
        assert_eq!(fs::read_to_string(source.join("a.txt")).unwrap(), "third");
        assert!(check(&root, &source, Channel::Stable).unwrap().up_to_date());

        // A developer checkout (not the launcher's own) is only asked about: nothing fetched.
        let dev = t.join("dev");
        git(&t, &["clone", "--quiet", &upstream.to_string_lossy(), &dev.to_string_lossy()]).unwrap();
        git(&dev, &["checkout", "--quiet", "--detach", "HEAD~2"]).unwrap();
        crate::setup::write_setting(&root, "Remote", &upstream.to_string_lossy()).unwrap();
        let refs_before = git(&dev, &["for-each-ref"]).unwrap();
        let d = check(&root, &dev, Channel::Stable).unwrap();
        assert_eq!(d.target.as_ref().unwrap().0, "v0.10.0");
        assert!(d.known && d.changelog.len() == 1, "{d:?}");
        // New upstream commits it does not have: named, not fetched, changelog unknown.
        commit(&upstream, "a.txt", "fifth");
        let d = check(&root, &dev, Channel::Nightly).unwrap();
        assert!(!d.known && d.changelog.is_empty() && !d.up_to_date(), "{d:?}");
        assert_eq!(git(&dev, &["for-each-ref"]).unwrap(), refs_before, "the checkout's refs are untouched");
        assert!(git(&dev, &["cat-file", "-e", &format!("{}^{{commit}}", d.commit)]).is_err());

        // Local changes, or a checkout that is not the launcher's own, are left alone.
        fs::write(source.join("a.txt"), "edited").unwrap();
        assert!(apply(&root, &source, "origin/main").is_err());
        assert!(apply(&root, &upstream, "v0.2.0").is_err());
        assert_eq!(fs::read_to_string(upstream.join("a.txt")).unwrap(), "fifth");
    }

    #[test]
    fn download_page_names_this_version() {
        // web/index.html states the version it offers; it must match Cargo.toml's.
        let page = include_str!("../web/index.html");
        let want = format!("<span id=\"version\">{}</span>", env!("CARGO_PKG_VERSION"));
        assert!(page.contains(&want), "web/index.html does not say version {}", env!("CARGO_PKG_VERSION"));
    }
}
