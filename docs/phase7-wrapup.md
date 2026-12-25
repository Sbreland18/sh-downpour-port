# Phase 7 wrap-up

Details: [phase7-launcher.md](phase7-launcher.md).

| Item | State | Where |
| :--- | :--- | :--- |
| Launcher with its own look, sounds and accessibility options | Working | `launcher/ui/app.slint`, `launcher/src/sounds.rs` |
| Check of the player's copy (package, ISO, folder) | Working, 1,329 files | `launcher/src/evidence.rs` |
| Local build from the player's copy | Working on Windows, 3 min 44 s on the dev PC | `launcher/src/pipeline.rs` |
| Install, portable, uninstall, profiles, mods, modules, logs, updates | Working in scratch folders | `launcher/src/` |
| Add to Steam | Working on a made-up list | `launcher/src/steam.rs` |
| Download page | Written, not hosted | `launcher/web/` |
| Linux launcher and AppImage | Built and started in the cloud; no game build on Linux yet | `launcher/packaging/linux/` |

**Needs the owner's approval**

* The v0.1.0 tag and release, and hosting the download page.
* Add to Steam on the real Steam profile.
* Code signing (not planned).
