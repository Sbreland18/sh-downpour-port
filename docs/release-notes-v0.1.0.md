# v0.1.0 (draft, not released)

The first release of an unofficial PC port of the Xbox 360 game Silent Hill: Downpour. **No game files are included.** The download is
a launcher: it checks your own copy (disc image, Games on Demand package or extracted folder) and builds the game from it on your PC.

**Expect an early version.**

* Only the opening levels have been played. Later levels, bosses and saves from them are untested.
* Tested on one Windows 11 PC with an RTX 5090. AMD and Intel graphics cards are untested.
* The game has never been run on Linux or a Steam Deck. The Linux launcher was only started without a graphics card, and a build of the
  game with it was not tried.

**What it has:** Direct3D 12 and Vulkan, unlocked frame rate, ultrawide and 16:10, mouse and keyboard or controller, HDR10, DLSS, FSR and
XeSS (Windows), optional ray tracing and path tracing (off by default), Photo Mode, achievements, and PC settings in the game's own menus.

**You need:** your own copy of the game, about 12 GB of free space, and the build tools that the launcher's This PC page checks for.
Linux also needs glibc 2.35 or newer and `libxkbcommon-x11`.

The files are not code-signed, so Windows SmartScreen may warn you. Compare the SHA-256 with `SHA256SUMS` first.

Known problems: [open-items.md](open-items.md).
