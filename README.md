# Silent Hill: Downpour (Xbox 360): native PC port

A native x86-64 PC port of the Xbox 360 game, built by static recompilation: the game's PowerPC code is translated to
C++ ahead of time, with no CPU emulation at run time.

**State:** the opening levels play on Windows, on Direct3D 12 and Vulkan, with a mouse and keyboard or a controller. PC
Settings in the game's own menus has the display options, upscalers, frame generation, ray tracing and path tracing. The
later levels are untested, and the game has never been run on Linux.

**Playing it:** the launcher in `launcher/` checks your copy, builds the game on your PC and starts it
([docs/phase7-launcher.md](docs/phase7-launcher.md)). There is no release yet.

**Next:** rebuilding the game as ordinary C++ in `native/`, compared function by function with the translated code
([docs/phase8-coverage.md](docs/phase8-coverage.md)). This has only begun.

> **Bring your own copy. No game files are included.** This repository holds only the port's own code. The game is built
> locally from the player's own legally obtained copy. This project is not affiliated with or endorsed by the game's
> publisher; all icons and artwork here are original.

What is left: [docs/open-items.md](docs/open-items.md). The engineering specification is [CLAUDE.md](CLAUDE.md).
