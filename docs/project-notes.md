# Project notes

* Dev PC: Windows 11, RTX 5090. LLVM in `C:\Program Files\LLVM` (not on PATH by default), CMake, Ninja, Python 3,
  VS 2022 Build Tools.
* Bootstrapped from `Sbreland18/NFSMostWanted-port` `main` at `0919952`, without its patches, docs, launcher, title
  configs, icons, bindings, archive reader, effect list, menu-edit tools or the tests that run that game. The
  launcher is taken over in Phase 7. The per-title build framework is kept with one title, `downpour`.
* Names: targets `DownpourRecomp` / `DownpourHeadless`, CMake options `DOWNPOUR_*`, window title "Silent Hill: Downpour".
* Fork branches `downpour` start from `nfsmw` in both XenonRecomp (`43f5894`) and XenosRecomp (`0ba87df`).
  XenonRecomp has since gained the changes listed in docs/recomp-status.md; XenosRecomp is unchanged.
* Guest addresses in comments under `runtime/` belong to earlier ports. They are not evidence for this title.
* Game data is local and git-ignored: `Game Files/` (the dump) and `source/downpour/` (image, extracted disc, unpacked
  executable).
