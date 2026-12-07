# Changelog

## 0.2.0 (2026-12-07)

### Added
- **Weavon engine.** The plugin can now convert documents with
  [Weavon](https://github.com/weavon/weavon), a Rust reimplementation of
  Pandoc, loaded in-process from `weavon_c.dll`. No external `pandoc.exe` and
  no process start per document, so viewing is much faster.
- **Conversion engine** setting: *Automatic* (default), *Pandoc executable
  only*, or *Weavon library only*.
- *Automatic* uses Weavon when `weavon_c.dll` is present next to the plugin
  (or in its `bin` subdirectory) and falls back to `pandoc.exe` when the DLL is
  missing or Weavon fails on a particular document.
- Weavon 0.3.0 support: the mapped reader is checked against
  `weavon_list_input_formats`, and conversions use `weavon_convert_ex` with
  Weavon's own `timeout_ms` and a cancel token. A Weavon 0.2.0 DLL still works,
  without these.
- The **Test** button in the settings dialog reports both engines: Weavon's
  library path, version, reader count and timeout mode, and Pandoc's path,
  version and reader count.
- Release package `PandocViewer-0.2.0-far3-x64-with-weavon.zip` bundles
  Weavon 0.3.0's official prebuilt `weavon_c.dll` (no VC++ runtime needed) and
  Weavon's license files, so a Pandoc installation is no longer required.
- GitHub Actions build: MSVC Debug and Release builds with tests; download of
  the prebuilt `weavon_c.dll` pinned by SHA-256, with a runtime-dependency
  check and a smoke test of its C ABI over all sample documents; release
  assets attached automatically when a GitHub Release is published.

### Changed
- Known extensions are converted in Weavon's Pandoc-compatible mode
  so the text matches Pandoc's output; unmapped extensions forced through
  `pview:` use Weavon's own format detection.
- The conversion timeout applies to both engines. Weavon stops itself at the
  deadline. Because its checks are cooperative, the plugin waits at most
  3 seconds longer, then cancels the conversion and stops waiting; the
  conversion ends in the background and frees its own memory.
- Unit tests print per-suite progress and are capped at 120 seconds in CTest.

### Fixed
- An invalid or damaged `weavon_c.dll` is reported as an ordinary error
  instead of raising Windows' modal "Bad Image" dialog inside Far Manager.

### Known limitations
- Weavon runs inside Far Manager's process: a hard crash in the library would
  close Far. Choose *Pandoc executable only* if process isolation matters.
- Weavon's timeout and cancellation are cooperative: a stage without
  checkpoints can run past the timeout in the background.
- Input and output are limited to 64 MiB per document with Weavon.

## 0.1.0

- First release: Far Manager 3 x64 plugin that converts documents with an
  external `pandoc.exe` and opens the UTF-8 result in Far's internal Viewer.
- `View with Pandoc` plugins-menu command and `pview:` command prefix, with
  full Unicode path support and F3 integration through Far file associations.
- Deterministic Pandoc discovery, reader check against
  `--list-input-formats`, binary-file guard for unmapped extensions,
  configurable timeout, and optional diagnostic logging.
