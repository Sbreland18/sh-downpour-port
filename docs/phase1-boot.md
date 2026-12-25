# Phase 1: headless boot

2026-12-24, Windows 11, clang-cl 23.1.5. The recompiled game starts, runs its main loop and loads the main menu's
level with no window, renderer or sound output.

```
build/main/runtime/DownpourHeadless.exe source/downpour/default_unpacked.xex --game-dir source/downpour/game \
    --save-dir build/run/save --mods-dir build/run/mods --timeout 55 --log build/run/boot.log
```

**Verified.** The 55-second run made 1,644 swaps (30 a second) and ended only because of the timeout. File order: `Xbox360TOC.txt`,
`Coalesced_INT.bin`, `GlobalShaderCache-Xbox360.bin`, the script packages, `Startup_INT.xxx`, `SHEntry.xxx`,
`loader_default_SF.xxx`, `SHMenu.xxx`, then `01_front_start.xxx` at about 14 s. The `ctest`s `boot_reaches_main_loop`
(300 swaps) and `boot_reaches_front_end` (`01_front_start` requested) pass, and neither log has a `STUB` line.

## What had to be fixed

* **4 KB and 64 KB pages need separate address ranges.** The game's allocator asks for either size (`sub_829C5908`)
  and later tells them apart by address, in `sub_829C56B0` (reallocate) and `sub_829C59E8` (free):

  ```
  829C56DC rlwinm r11,r4,0,0,1      ; address & 0xC0000000
  829C56E0 lis r10,16384            ; 0x40000000
  829C56E4 cmplw cr6,r11,r10        ; equal: a 64 KB page, look it up in the pool table
  ```

  The runtime put both at `0x40000000`, so 4 KB blocks were looked up in a table they are not in. That damaged a hash
  table and the main thread looped in it (`sub_8230B580`). 4 KB pages now come from `0x00010000` to `0x3FFFFFFF`
  (`GuestMemory::AllocSmallPages`; checked by `guest_memory_views`).
* **Occlusion queries** (PM4 `0x5B`, `EVENT_WRITE_ZPD`) were ignored, and the render thread waited for the result
  forever: `sub_82D14A40` polls while both words are `0xFFFFFEED` (`82D14B70 cmpwi cr6,r10,-275`). The packet and the
  register that holds the result's address (`0x2325`) are in `sub_82D2B370`.
* **System calls** that were stubs: `InterlockedPopEntrySList`, `InterlockedFlushSList` (the matching push is in the
  title, `sub_8326E9B0`), `KeInitializeDpc`, `FscSetCacheElementCount`, `MmMapIoSpace`, `XexLoadImage`,
  `XAudioGetSpeakerConfig`, `XAudioEnableDucker`, `XamUserGetDeviceContext`, `XamVoiceIsActiveProcess`,
  `XNotifyPositionUI`, `XGetVideoCapabilities`, and file information class 26. Each caller is quoted at its function.

## Limits

* Occlusion queries always report "visible"; samples are not counted.
* The stub check covers only this path, from start to the menu level with no input.
* `XMsgInProcessCall(app FC, message 00058046)` is not handled and returns a failure, which the game accepts.
