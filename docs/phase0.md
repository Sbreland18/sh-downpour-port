# Phase 0: extraction and static recompilation

Everything here was read from the owner's own dump on 2026-12-24. The owner has no Title Update, so the port targets
the base `default.xex`, permanently.

## Dump

* GOD package `4B4E0823/00007000/FAC3354F4B478B4471FE`: LIVE header (45,056 bytes) and 29 data files. SHA-256 of all
  30 files: [dump-sha256.txt](dump-sha256.txt).
* The package's own hash tree holds: 1,176,049 blocks, 0 bad hashes, 0 broken links; the header has the first master
  hash. The sector-offset flag is clear.
* `god2iso.py` gives a 4,817,096,704-byte image; `gdf_extract.py` gives 1,331 files in 7 directories
  ([disc-sha256.txt](disc-sha256.txt)).

| File | Bytes | SHA-256 |
| :--- | ---: | :--- |
| `default.xex` | 8,056,832 | `c686cbff8facad6fb6b78ed98e5a5a2f4f19337ef83517f56195a56b0db2c8d7` |
| `default_unpacked.xex` | 25,706,496 | `ed1e6ed9bffc7c4d80176011b62138fdf08d348ffb98a91868841fa3a00692bd` |

`default_unpacked.xex` comes from `tools/xex_unpack.py`, which checks every block's SHA-1. It has not been compared with
XexTool's output for this title.

## Executable

| | |
| :--- | :--- |
| Title ID / Media ID / version | `4B4E0823` / `7D387D17` / 0.0.0.3, disc 1 of 1 |
| PE name, timestamp | `SHGame-XeReleaseLTCG.pe`, 2012-02-13 20:06:39 UTC (XEX and PE agree) |
| Load address, entry point, image size | `0x82000000`, `0x83008448`, `0x1880000` |
| Stack, TLS | `0x40000`; 64 slots, no TLS data |
| Encryption, compression | AES, LZX |
| `.text` | `0x82300000` to `0x8333023C` |
| `.pdata` | `0x8229CC00`, 48,074 entries, 63 exception-flagged (60 with the handler word `0x8332F81C`) |
| Imports | `xboxkrnl` 350 records, `xam` 226, both 2.0.20871.0 (minimum 2.0.13599.0) |
| Static libraries | XDK 2.0.20871: D3D9LTCG, D3DX9, XGRAPHC, XAUDIO2, XAPOFX, XAPOBA, X3DAUDL, XMP, XMCORE, XNET, XONLINE, XPARTY, XHV2, XAPILIB; compiler and CRT 11886 |
| Achievements (XDBF) | 41, 1,000 gamerscore |

## Engine and content

* **Unreal Engine 3**, package version 756: 1,293 `.xxx` packages, 3 `.tfc` texture caches, `Coalesced_*.bin`.
* **Package compression is XMemCompress LZX**, 128 KB blocks. 1,275 packages have a plain summary with compressed
  chunks inside; the others are compressed whole. `tools/lzx.py` decoded three whole packages and two chunks.
* **UI is Scaleform GFx.** No XUI strings were found.
* **Movies** are 4 `.wmv` files (two are `_3d` versions). `start_trailer.wmv` is WMV3 (WMV9), 1024x576, with WMA Pro
  audio (2 channels, 44.1 kHz, format tag `0x162`).
* **Audio** is XAudio2. The sound format inside the packages has not been checked.
* **Middleware strings:** PhysX, FaceFX.
* **Shaders:** `GlobalShaderCache-Xbox360.bin` holds native containers: `0x102A1100` occurs 232 times and `0x102A1101`
  85 times, and the legacy magic does not occur. It is the first candidate for shader prebuild.
* **Multiplayer:** no matchmaking or System Link strings, which fits a single-player game. The XNET and XPARTY
  libraries are linked, so this gets confirmed in the menus in Phase 3.

Recompilation counts: [recomp-status.md](recomp-status.md).
