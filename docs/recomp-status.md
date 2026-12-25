# Recompilation status

2026-12-24, `XenonRecomp` fork branch `downpour` at `05fcc63`, from `default_unpacked.xex` (docs/phase0.md).

| Count | Value |
| :--- | ---: |
| Functions | 66,093 |
| Unsupported instructions | 0 |
| Switch errors | 0 |
| Undecodable instructions | 0 |
| `// ERROR` lines | 0 |
| Split functions (`find_split_functions.py`) | 0 |
| Missed jump tables (`find_missed_tables.py`) | 0 |
| Jump tables / cases | 133 / 3,550 |

## What had to be fixed

* **Jump tables.** This compiler (link-time code generation) schedules table jumps differently, and `XenonAnalyse`
  found none. It now follows the jump target back through the register definitions. `find_missed_tables.py` knows only
  the older order, so its 0 says little here; the real check is a separate survey of every `bctr`, which gives the same
  133 tables. Thirteen of them are in functions without `.pdata`.
* **Regression check** on the previous port's executable: 526 of its 529 hand-checked tables are found, with
  identical label lists. Two more tables are reported that its list lacks (`0x8239CAEC` and `0x8239CB54` *in that
  game*); this was not looked into.
* **26 instructions** were missing (3,443 uses). The code generated for 73 real uses, covering all of them but `bdzf`,
  was compared with a separate scalar model on 400,000 random cases each: 0 differences. `bdzf` was checked by reading.
* **`bne +4`** (a branch to the next instruction) split three functions; fixed in the analyzer.

## Builds

Windows 11, clang-cl 23.1.5, CMake 4.4.4, `RelWithDebInfo`:

| Build | Warnings | `ctest` |
| :--- | ---: | :--- |
| Full (`build/main`) | 0 | 15 of 15 |
| Windows host-only (`build/host`) | 0 | 15 of 15 |
| Linux host-only | 0 | 14 of 14, 1 skipped |

The Linux build ran in the cloud at `77b574e`: Ubuntu 24.04.5, Clang 18.1.3, CMake 3.28.3, 668 steps. All 25 SDKs that
apply were in place. NRD was left out (needs CMake 3.30), and FSR, XeSS and Streamline have only Windows binaries.
`xex_unpack_downpour` was skipped, as there is no game data. `-Wall -Wextra` on 90 first-party files gave 159 warnings:
155 missing `pNext` initializers in `vulkan_device.cpp` and 4 unused names in `imports.cpp` (one removed since; three are
unused only while the host-only import table is empty). No Linux run used a GPU or the game.

These are the results at the end of Phase 0. The code has since run up to the main menu: [phase1-boot.md](phase1-boot.md).
