# native/

Phase 8 (CLAUDE.md, 11A): the game rebuilt as ordinary C++.

* `core/` and the later subsystem folders are the replacement code. They may not include anything from `recomp/`, the kernel
  shims or the PowerPC headers (the LZX decoder in `runtime/kernel/` is plain host code and is shared); `DownpourNative` is linked without them, so a stray include fails the build.
* `parity/` is the only place that knows both sides: it runs the translated function and the native one on the same inputs.
* `coverage.toml` lists, per subsystem, the original functions it replaces and its state. `tools/coverage_map.py` counts them.

State: `written` (no proof yet), `verified` (the parity test agrees), `in use` (the port calls it instead of the original).
Notes: `docs/phase8-coverage.md`, `docs/phase8-baseline.md`.
