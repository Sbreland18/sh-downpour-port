# tools

- `XenonRecomp/`, `XenosRecomp/`: submodules, the owner's forks on branch `downpour` (CPU and shader translation).
- `fetch_sdks.py`: the pinned SDK files, into git-ignored folders under `runtime/thirdparty/` (`--check` only reports).
- `god2iso.py`, `gdf_extract.py`, `xex_unpack.py` (with `lzx.py`), `xex_info.py`: dump to unpacked executable.
- `recomp.ps1`: rebuilds XenonRecomp, regenerates `recomp/downpour/generated` and counts its errors.
- `downpour/`: `config.toml` and `switch_tables.toml` for this title.
- `find_helpers.py`, `find_missed_tables.py`, `find_split_functions.py`, `find_data_code_refs.py`, `pdata_scan.py`,
  `switch_report.py`, `show_code.py`, `xref_addr.py`, `bbuf.py`: static analysis.
- `gen_import_stubs.py`: the import table, run by the build. `build_vulkan_layers.py`: the validation layers.
- `icon/make_icon.py`: draws the icon (original art).
