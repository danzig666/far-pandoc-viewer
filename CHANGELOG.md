# Changelog

## 0.2.0 (2026-12-05)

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
- The **Test** button in the settings dialog reports both engines: Weavon's
  library path and version, and Pandoc's path, version and reader count.
- Release package `PandocViewer-0.2.0-far3-x64-with-weavon.zip` bundles
  `weavon_c.dll` (Weavon 0.2.0, built with the static VC++ runtime) and
  Weavon's license files, so a Pandoc installation is no longer required.
- GitHub Actions build: MSVC Debug and Release builds with tests, a
  `weavon_c.dll` build with a smoke test over all sample documents, and
  release assets attached automatically when a GitHub Release is published.

### Changed
- Known extensions are converted in Weavon's Pandoc 3.13 compatibility mode
  so the text matches Pandoc's output; unmapped extensions forced through
  `pview:` use Weavon's own format detection.
- The conversion timeout applies to both engines. A timed-out Weavon
  conversion cannot be killed; the plugin stops waiting and the conversion
  finishes in the background, then frees its own memory.
- Unit tests print per-suite progress and are capped at 120 seconds in CTest.

### Fixed
- An invalid or damaged `weavon_c.dll` is reported as an ordinary error
  instead of raising Windows' modal "Bad Image" dialog inside Far Manager.

### Known limitations
- Weavon runs inside Far Manager's process: a hard crash in the library would
  close Far. Choose *Pandoc executable only* if process isolation matters.
- Weavon has no input-format list, so unsupported formats surface as a
  conversion error (and, in *Automatic*, a fallback to Pandoc).
- Input and output are limited to 64 MiB per document with Weavon.

## 0.1.0

- First release: Far Manager 3 x64 plugin that converts documents with an
  external `pandoc.exe` and opens the UTF-8 result in Far's internal Viewer.
- `View with Pandoc` plugins-menu command and `pview:` command prefix, with
  full Unicode path support and F3 integration through Far file associations.
- Deterministic Pandoc discovery, reader check against
  `--list-input-formats`, binary-file guard for unmapped extensions,
  configurable timeout, and optional diagnostic logging.
