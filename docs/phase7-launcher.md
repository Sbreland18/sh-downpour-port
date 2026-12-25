# Phase 7: launcher and local builder

`launcher/` (Rust 1.100.1, Slint 1.19.1). It started from the launcher of NFSMostWanted-port. Nothing was downloaded to build it
on the dev PC: Rust and every crate in `Cargo.lock` were already there.

## What it does

* Pages **Home, This PC, Your Copy, Build, Settings, Mods & Tools** (`ui/app.slint`), plus About and Achievements. Slate, fog and
  rust with falling rain; Light mode, High contrast, and Reduced motion (which stops the rain and the grain). The two sounds, a
  drop and a breath of rain, are generated (`src/sounds.rs`). System fonts only.
* **Your Copy** takes a GOD package, an `.iso` or an extracted folder and checks 1,329 files by SHA-256 against
  `src/manifest_files.rs`, which `tools/make_manifest.py` makes from `disc-sha256.txt`. The disc's two `$SystemUpdate` files are left
  out: they are the console's own update.
* **Build** runs pre-flight, extract, unpack, build XenonRecomp, translate, configure, compile and shader preparation
  (`src/pipeline.rs`), with progress, a log and Cancel. A launcher that is not inside a checkout offers **Get source**.
* **Play** passes `--config-dir`, `--save-dir` and `--mods-dir` of the selected profile (`src/setup.rs`).
* Install for this user or run portable, uninstall, profiles, upscaler modules, DLSS 5 slot, mods with a load order, Add to Steam,
  Save All Logs, Stable and Nightly updates.
* `web/`: the download page. `tools/package.py`: packages the exe, licences, changelog and `SHA256SUMS`, and refuses an exe that
  holds the packager's user folder path. `make-appimage.sh` also puts the crates' licence list inside the AppImage.

## Verified (Windows 11, RTX 5090, 2026-12-25; all in scratch folders under `build/`)

| What | Result |
| :--- | :--- |
| `cargo build --release --locked --offline` | 0 warnings |
| `cargo test --release --locked --offline` with `DOWNPOUR_COPY` = the owner's GOD package | 30 passed, 3 ignored |
| Search of Documents | the package, the `.iso` and the extracted folder found |
| `--verify-path` on the folder and on the `.iso` | "all 1329 files match", 7.5 s and 3.3 s |
| `--build-headless` from the GOD package | exit 0 in 3 min 44 s; 26,149 pixel and 1,481 vertex shaders, 0 failed; 7.4 GB |
| `--launch` of that build | main menu reached, 6,325 frames in 45 s, 0 ERROR lines; stopped by hand |
| `--choose install`, `--choose portable`, `--uninstall` | files and shortcuts made; uninstall kept profiles, mods and settings |
| `--add-to-steam` twice on a made-up `shortcuts.vdf` | written, with a backup of the old list on the second run |
| `--save-logs` | zip with diagnostic, log and mod list; no saves |
| `--check-updates` | "no release yet (no v* tag)" |
| `real_remote` test: clone with submodules, step back, update | passed, 66 s |
| Packaged exe, portable, building from that fresh clone after `fetch_sdks.py` (47 s) | exit 0 in 3 min 24 s, 0 warnings, 0 failed shaders |
| `package.py --channel nightly --out build/run/pkg` | packaged; the user name is not in the exe |

## Linux packages

The build needs clang 18+, CMake 3.25+, Ninja, Python 3, Git, pkg-config and the development packages listed in `CLAUDE.md`,
section 5. The launcher's window needs `libxkbcommon-x11`. `make-appimage.sh` takes only the pinned appimagetool 1.9.1 and uses the
AppImage runtime inside it.

Run in the cloud at `2795aba` (Ubuntu 24.04.5, Clang 18.1.3, Rust 1.100.1), as reported by that run: launcher 0 warnings, 31 tests passed
and 3 ignored; AppImage 12,155,384 bytes with the licence list of 423 crates inside; the six pages and About fit at 1120x700 and 900x600
under Xvfb, also with only DejaVu Sans installed. Headings are sans-serif there. The port's host-only build: 0 warnings, 0 with
`-Wall -Wextra`, 16 tests passed and 1 skipped.

## Limits

* On Linux: no graphics card was present, so This PC said that the game cannot run. Get source, Install, Add to Steam, a build of the
  game and mounting the AppImage with FUSE were not tried. About names `docs/third-party-licenses.md`, which is not in the AppImage.

* The buttons were driven by command-line options and pictures, not by hand. Cancel, drag and drop, a controller, and creating or
  deleting a profile in the window were not tried. `--uninstall --remove-profiles` is covered by a unit test only.
* The **Get source** button was not pressed; its clone and update code ran against the real repository (below).
* A real Steam library, and a PC without the build tools, were not tried.
* The exe is not signed.
