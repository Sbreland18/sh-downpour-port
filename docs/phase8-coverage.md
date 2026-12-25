# Phase 8: coverage

What the title's code consists of, and what has a native replacement. The table is written by `python -I tools/coverage_map.py`,
which also writes the list of all functions to `build/coverage.csv` (local). Replacements are listed in `native/coverage.toml`.

<!-- map -->
| Subsystem | Functions by evidence | Inferred | Code, KB | Native, verified |
| :--- | ---: | ---: | ---: | ---: |
| AI and navigation | 2,924 | 1,971 | 1,083 | 0 |
| Animation | 1,648 | 1,611 | 1,038 | 0 |
| PhysX (library) | 717 | 4,041 | 1,013 | 0 |
| Downpour gameplay | 2,273 | 1,551 | 780 | 0 |
| Actors and gameplay framework | 1,699 | 1,002 | 780 | 0 |
| Rendering | 1,669 | 1,258 | 679 | 0 |
| Level scripting (Kismet, Matinee) | 1,472 | 741 | 468 | 0 |
| Engine source files | 219 | 1,146 | 426 | 2 |
| Interface (Scaleform) | 891 | 654 | 386 | 0 |
| World and levels | 524 | 664 | 340 | 0 |
| Particles | 774 | 540 | 306 | 0 |
| Input and control | 772 | 419 | 229 | 0 |
| Online and network | 572 | 411 | 220 | 0 |
| Objects and scripts | 532 | 286 | 185 | 0 |
| Sound | 385 | 275 | 136 | 0 |
| Physics | 260 | 159 | 126 | 0 |
| Camera | 327 | 153 | 125 | 0 |
| Saves | 260 | 193 | 109 | 0 |
| Editor remains | 243 | 88 | 55 | 0 |
| Console kernel calls | 282 | 0 | 4 | 0 |
| Unplaced | 0 | 30,487 | 8,080 | 11 |
| **All** | **18,443** | **47,650** | **16,576** | **13** |
<!-- /map -->

"By evidence" comes from the executable itself: the engine's tables of script function names, class registrations with their
method tables, source file names and kernel call stubs. "Inferred" means that all callers, or the neighbours on both sides, belong to one
subsystem. It is a guide for planning, not proof. Grouping of classes into subsystems goes by their names.

"Unplaced" is where the engine's inner code without class names is, with the console's libraries (graphics, sound, C runtime), Scaleform
and FaceFX. The Xbox libraries need no reconstruction: the native game calls the PC runtime instead.

## Verified

| Subsystem | Functions | Test | Result (2026-12-25) |
| :--- | ---: | :--- | :--- |
| Core: memory, text and maths | 13 | `native_parity`, `native_core` | 0 differences; 10 million inputs each for Sin, Cos and Exp, 200,000 to 2 million for the others, all 16,384 sine table entries |

## Written, not yet compared with the original functions

| Subsystem | What it does | Checked so far (2026-12-25) |
| :--- | :--- | :--- |
| Package reader (`native/package/`) | Unpacks the title's `.xxx` packages and reads their names, imports, exports and object data | Opens all 1,293 packages (7.0 GB unpacked, 42 s). `tools/check_packages.py`: same bytes and tables as `tools/upk.py`, which has its own decoder, on all 1,293. `native_package`: 200,000 damaged packages survived, every shortened one refused |
| Script code reader (`native/script/`) | Turns the bytecode of functions, states, classes and structures into a tree of instructions | `NativePackageList --scripts`: all 12,590 blocks (8,065 not empty, 153,191 instructions) end exactly on both stored sizes, and every jump lands on an instruction. `native_package`: 200,000 damaged functions survived. Whether each instruction *means* what its name says is only shown by running it |

The first comparison failed in `upk.py`: its decoder expected a padding byte that the console's encoder leaves out after an uncompressed
block of odd size. The C++ decoder already allowed for that.

Nothing native is used by the running game yet, so every subsystem still depends on the recompiled code.

## Scale

13 of 66,093 functions are done. The phase asks for the whole game, including Unreal Engine 3's script machine and renderer, PhysX and
Scaleform. PhysX and Scaleform are third-party libraries whose sources are not available to this project; how to replace them is an
open decision.

## Order

1. Core: lists, text, names, files and archives, maths.
2. Objects: classes, properties, loading of objects, then the script machine (its 79 kinds of instruction are decoded; the original's
   handlers are known by address for each script function it calls). Most of Downpour's own gameplay is script inside the
   game's packages, so a native script machine carries it without rewriting each script.
3. World, actors, collision and physics; animation; AI; level scripting.
4. Renderer straight onto the RHI, sound, interface, input, saves.

Before step 2: repeatable play (see [phase8-baseline.md](phase8-baseline.md)).
