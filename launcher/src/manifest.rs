//! The game and the files its disc must hold (path inside the Xbox 360 game partition, size and
//! SHA-256), for the launcher's check of the player's own copy (CLAUDE.md §11). Facts only, as
//! recorded in docs/phase0.md and docs/disc-sha256.txt; no game data. $SystemUpdate is left out. The file list is in
//! manifest_files.rs, written by launcher/tools/make_manifest.py.

#[derive(Debug)]
pub struct DumpFile {
    pub path: &'static str,
    pub size: u64,
    pub sha256: &'static str,
}

mod files {
    use super::DumpFile;
    include!("manifest_files.rs");
}

/// default.xex: the quick check and the game's identity.
pub const XEX: &str = "default.xex";
/// What tools/xex_unpack.py makes of it.
pub const UNPACKED: &str = "default_unpacked.xex";

#[derive(Debug)]
pub struct Game {
    /// The folder name everywhere: tools/<id>, source/<id>, recomp/<id>; also `<id>.log`.
    pub id: &'static str,
    pub name: &'static str,
    pub title_id: &'static str,
    /// The CMake target and executable name (no extension).
    pub target: &'static str,
    /// SHA-256 of default_unpacked.xex (docs/phase0.md).
    pub unpacked_sha256: &'static str,
    pub files: &'static [DumpFile],
}

impl Game {
    pub fn xex(&self) -> &'static DumpFile {
        self.files.iter().find(|f| f.path == XEX).expect("the list has default.xex")
    }
    pub fn total_size(&self) -> u64 {
        self.files.iter().map(|f| f.size).sum()
    }
}

pub static GAME: Game = Game {
    id: "downpour",
    name: "Silent Hill: Downpour",
    title_id: "4B4E0823",
    target: "DownpourRecomp",
    unpacked_sha256: "ED1E6ED9BFFC7C4D80176011B62138FDF08D348FFB98A91868841FA3A00692BD",
    files: files::DOWNPOUR,
};

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn the_list_is_whole() {
        assert_eq!(GAME.files.len(), 1329, "docs/disc-sha256.txt without $SystemUpdate");
        assert_eq!(GAME.files.iter().filter(|f| f.path == XEX).count(), 1);
        for f in GAME.files {
            assert_eq!(f.sha256.len(), 64, "{}", f.path);
            assert!(f.sha256.chars().all(|c| c.is_ascii_hexdigit()), "{}", f.path);
            assert!(!f.path.starts_with('/') && !f.path.contains('\\') && !f.path.contains(".."), "{}", f.path);
        }
        assert_eq!(GAME.unpacked_sha256.len(), 64);
        // The list is the one Phase 0 recorded.
        let doc = include_str!("../../docs/disc-sha256.txt");
        for f in GAME.files {
            assert!(doc.contains(&format!("{} ", f.sha256.to_ascii_lowercase())), "{}", f.path);
        }
    }
}
