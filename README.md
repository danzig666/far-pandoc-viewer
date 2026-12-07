# Pandoc Viewer for Far Manager 3

Pandoc Viewer is a native AMD64/x64 Far Manager 3 plugin that opens modern
document formats as readable text in Far's own internal Viewer.

Pandoc Viewer does not render DOCX, ODT, EPUB, or other formats itself. It
converts the selected document to a unique UTF-8 plain-text or Markdown
temporary file with one of two engines, and asks Far Manager to open that file
in its native Viewer. The original document is never modified.

```text
source document -> Pandoc Viewer -> weavon_c.dll (in process, optional)
                                   or pandoc.exe (external process)
                                -> UTF-8 temp file -> Far Viewer
```

- **Weavon** (recommended): the C library of
  [Weavon](https://github.com/weavon/weavon), a Rust reimplementation of
  Pandoc, loaded from `weavon_c.dll`. It converts inside Far Manager's process,
  with no separate Pandoc installation and no process start per document,
  which makes viewing much faster than with `pandoc.exe`.
- **Pandoc**: an external `pandoc.exe`, as in 0.1.0. Used when the Weavon
  library is absent, when selected explicitly, or as a fallback.

See [CHANGELOG.md](CHANGELOG.md) for what changed in each version.

## Download

Get the latest package from the
[Releases page](https://github.com/danzig666/far-pandoc-viewer/releases):

- `PandocViewer-<version>-far3-x64-with-weavon.zip`: the plugin with
  `weavon_c.dll` bundled. Works without Pandoc. Recommended.
- `PandocViewer-<version>-far3-x64.zip`: the plugin alone; needs `pandoc.exe`.

Builds of every commit are also available as artifacts of the
[Build workflow](https://github.com/danzig666/far-pandoc-viewer/actions/workflows/build.yml)
(GitHub login required).

## Requirements

- 64-bit Windows and Far Manager 3 x64 (Far 3.0 build 6000 or newer).
- At least one engine: `weavon_c.dll` next to the plugin (see
  [Weavon engine](#weavon-engine-optional)), or a separately installed 64-bit
  or compatible `pandoc.exe`.
- For building: x64 MSVC, CMake 3.20 or newer, and a Windows SDK.

The normal package does not redistribute Pandoc. Portable placement is
supported by putting `pandoc.exe` next to `PandocViewer.dll` or in a `bin`
subdirectory.

## Install

1. Create `%FARHOME%\Plugins\PandocViewer`.
2. Unzip the release package into it. It contains `PandocViewer.dll`,
   `PandocViewer_eng.lng`, `PandocViewer_eng.hlf`, `README.md`, `LICENSE`,
   `CHANGELOG.md` and, in the `with-weavon` package, `weavon_c.dll` with
   Weavon's licenses in `weavon-licenses`.
3. Restart Far Manager. Do not use Far's `-co` cache-only switch on the first
   run after adding or replacing the plugin.
4. Open `F9 -> Options -> Plugins configuration -> Pandoc Viewer`.
5. Press **Test**. With the `with-weavon` package it reports
   *Weavon library found* and the Weavon version. For Pandoc, leave the path
   empty to use automatic discovery or select a particular `pandoc.exe`.
6. Choose plain text (the default) or Pandoc Markdown, the conversion engine,
   and a timeout.

Automatic discovery is deterministic:

1. explicitly configured executable;
2. `pandoc.exe` next to the plugin DLL;
3. `bin\pandoc.exe` below the plugin directory;
4. `pandoc.exe` found through `PATH`.

An explicitly configured but invalid path is reported as an error; it is not
silently replaced by another installation.

## Weavon engine (optional)

Weavon's C ABI (`crates/weavon-c`, header `include/weavon.h`) is loaded at run
time with `LoadLibraryExW`, so building the plugin needs no Rust toolchain and
the plugin still works with `pandoc.exe` alone when the DLL is absent.

The plugin looks for `weavon_c.dll` next to `PandocViewer.dll`, then in its
`bin` subdirectory. `PATH` is not searched, because the library runs inside
Far Manager's process. Its own dependencies are resolved only from its
directory and the system directories.

The `with-weavon` release package already contains the DLL: Weavon's own
prebuilt `weavon-c-v0.3.0-x86_64-pc-windows-msvc.zip` from its
[v0.3.0 release](https://github.com/weavon/weavon/releases/tag/v0.3.0), which
CI downloads and checks against a pinned SHA-256. It needs no Visual C++
runtime; CI verifies that it imports only Windows system DLLs. To install it by
hand, copy `lib\weavon_c.dll` from that archive next to `PandocViewer.dll`.

Weavon 0.2.0 DLLs still load; the plugin then does without the format list and
Weavon-side timeout described below.

The **Conversion engine** setting selects:

- **Automatic** (default): Weavon when `weavon_c.dll` loads; otherwise
  `pandoc.exe`. If Weavon reports an error for a particular document, the
  plugin retries it with `pandoc.exe` when one is available. Existing
  installations without the DLL behave exactly as before.
- **Pandoc executable only**: never loads Weavon.
- **Weavon library only**: never runs `pandoc.exe`; errors are reported as is.

How Weavon is called:

- Mapped extensions use the same reader name as Pandoc in Weavon's
  Pandoc-compatible mode (Pandoc 3.14 as of Weavon 0.3.0), so output matches `pandoc.exe` as closely as
  Weavon allows. An unmapped extension forced through `pview:` uses Weavon's
  native mode, which sniffs the input format. The binary-file guard applies to
  both engines.
- The mapped reader is checked against `weavon_list_input_formats` (Weavon
  0.3.0+), just as Pandoc's is checked against `--list-input-formats`. A
  missing reader is reported as unsupported, and *Automatic* falls back to
  Pandoc. With a 0.2.0 DLL, an unsupported reader shows up as a conversion
  error instead.
- Each conversion is sandboxed by Weavon (no file, network, or process
  access) and limited to 64 MiB of input and output.
- **Timeout.** The conversion runs on a worker thread through
  `weavon_convert_ex`, with the configured timeout as `timeout_ms` and a
  cancel token. Weavon stops itself at the deadline and returns a timeout
  error; in practice that is immediate. Weavon's checks are cooperative,
  though: a stage without checkpoints runs to its end first. So the plugin
  waits at most 3 seconds past the timeout, then cancels the token and stops
  waiting. The worker finishes in the background, frees its own result and
  the token, and holds a reference on `PandocViewer.dll` so the plugin cannot
  be unloaded under it. (With a 0.2.0 DLL there is no Weavon-side timeout or
  cancel: the plugin stops waiting at the timeout and the work runs to
  completion.) A timed-out Weavon conversion is not retried with Pandoc.
- A crash inside Weavon (as opposed to a Rust panic, which Weavon reports as an
  error) would take down Far Manager. Use **Pandoc executable only** if
  process isolation matters more than convenience. A caught panic can still
  print Rust's panic message on Far's console; Far redraws over it.

## Use from the plugins menu

Place the cursor on a document and select:

```text
F11 -> View with Pandoc
```

The plugin reads the current item and current directory through Far's panel
API, converts the document, and opens the generated UTF-8 file modally in
Far's Viewer. Closing the Viewer with Esc returns control to the plugin, which
then removes the temporary file and its unique directory.

## Use the `pview:` command prefix

Quoted Unicode paths are fully supported:

```text
pview:"C:\Munka\Településrendezés\előterjesztés.docx"
pview:"D:\Documents\日本語\example.odt"
```

An unquoted path also works when the entire command payload is the path:

```text
pview:C:\Temp\test.docx
```

Explicit `pview:` invocation is more permissive than the plugins-menu path. If
the extension is unknown, the plugin omits `--from` and lets Pandoc try its own
extension inference. A filename is always passed as one separately quoted
process argument; it cannot inject Pandoc options.

There is one guard on that permissive path. Pandoc does not reject binary input
when it has to infer the reader: it warns that it could not deduce the format,
falls back to `markdown`, and exits 0. Feeding it an executable would therefore
display binary garbage as a successful conversion, and on a large binary it
would consume the entire timeout first. So when the extension has no mapped
reader and the first 8 KB of the file contains a NUL byte, Pandoc Viewer refuses
the file and points at `Ctrl+Shift+F3` instead. Mapped formats never reach this
check, so ZIP-based DOCX, ODT, EPUB, and PPTX are unaffected.

## Seamless F3 file association

Pandoc Viewer does not claim to intercept Far's normal F3 operation. Use Far's
native file associations, which are the intended seamless integration:

1. Open `F9 -> Commands -> File associations` (the menu name may be shown as
   **File associations** directly in the Commands menu).
2. Press Ins to add an association.
3. Use this file mask:

   ```text
   *.docx,*.odt,*.epub,*.rtf,*.pptx,*.ipynb,*.html,*.htm,*.tex,*.latex,*.org,*.rst
   ```

4. Set **View command (used for F3)** to exactly:

   ```text
   pview:"!\!.!"
   ```

`!\` is Far's documented current-path meta-symbol and `!.!` is the current
long filename including its extension. Far does not add quotes itself, so the
quotes in the command are required. With this association, F3 runs the plugin;
`Ctrl+Shift+F3` still deliberately bypasses associations and opens Far's raw
internal Viewer.

Do not initially include ordinary `.txt` or `.md` files in this association;
Far already displays those directly without a Pandoc conversion.

## Settings

- **Pandoc executable**: empty for discovery or an explicit path. Relative
  configured paths are resolved below the plugin directory.
- **Output format**: plain text (default) or Pandoc Markdown.
- **Conversion engine**: Automatic (default), Pandoc executable only, or
  Weavon library only. See [Weavon engine](#weavon-engine-optional).
- **Timeout**: 5 to 3600 seconds; default 120 seconds.
- **Diagnostic logging**: disabled by default. When enabled, operational data
  is appended to `%TEMP%\FarPandocViewer\PandocViewer.log`. Document contents
  are never logged.

The Test button reports both engines: whether `weavon_c.dll` was found and
loaded, with its version, and the result of `pandoc --version` and
`pandoc --list-input-formats` (resolved executable, version, and detected
reader count). Results are cached for the Far process lifetime and invalidated
when settings change. A Weavon library that loaded stays loaded until Far exits.

## Supported file mapping

The automatic mapping is:

| Extension | Pandoc reader |
|---|---|
| `.docx` | `docx` |
| `.odt` | `odt` |
| `.epub` | `epub` |
| `.rtf` | `rtf` |
| `.pptx` | `pptx` |
| `.ipynb` | `ipynb` |
| `.html`, `.htm` | `html` |
| `.md`, `.markdown` | `markdown` |
| `.rst` | `rst` |
| `.tex`, `.latex` | `latex` |
| `.org` | `org` |

Before conversion, the mapped reader is checked against the installed
Pandoc's cached `--list-input-formats` output. A mapping is therefore not a
claim that every Pandoc release provides that reader. For example, Pandoc
3.6.4 does not expose a PPTX input reader even though it can write PPTX, so the
plugin reports `.pptx` as unavailable with that installation.

PDF and legacy Microsoft binary `.doc`, `.xls`, and `.ppt` formats are not
automatically mapped.

## Build and test

From an x64 Native Tools command prompt:

```powershell
cmake -S . -B build -A x64 -DBUILD_TESTING=ON
cmake --build build --config Debug --parallel
ctest --test-dir build -C Debug --output-on-failure
cmake --build build --config Release --parallel
cmake --install build --config Release --prefix dist/PandocViewer
cpack --config build/CPackConfig.cmake -C Release
```

GitHub Actions (`.github/workflows/build.yml`) builds and tests Debug and
Release on `windows-latest`; downloads Weavon's prebuilt `weavon_c.dll`
(release and SHA-256 pinned in the workflow's `env`), checks that it does not
need the VC++ runtime, and smoke-tests its C ABI against `samples` with
`tests/weavon_smoke.py` (options layout, format list, every sample through
`weavon_convert_ex`, and a cancelled token);
and uploads three artifacts: the plugin alone, the DLL alone, and the plugin
with the DLL bundled. When a GitHub Release is published, the same workflow
attaches `PandocViewer-<version>-far3-x64.zip` and
`PandocViewer-<version>-far3-x64-with-weavon.zip` to it.

### Releasing

1. Bump the version in `CMakeLists.txt`, `src/plugin.cpp`
   (`MAKEFARVERSION`), `resources/PandocViewer.rc` and `tests/dll_tests.cpp`,
   and add a `## <version>` section to `CHANGELOG.md`.
2. Merge to `main`, then push a tag: `git tag v<version> && git push origin v<version>`.
3. The Build workflow runs on the tag and creates the GitHub Release itself,
   with the `CHANGELOG.md` section as its notes and both zips plus
   `SHA256SUMS.txt` attached. It fails if that section is missing.

Publishing a release by hand in the GitHub UI also works; the workflow then
only attaches the zips. `.claude/settings.json` allows Claude Code to push
`v*` tags without asking, so it can do step 2 when asked to release.

CMake rejects Win32/x86 and non-MSVC configurations. The plugin uses C++20,
`/W4`, `/permissive-`, `/utf-8`, and the static MSVC runtime for simple
deployment. The binary has no link-time third-party dependency; Pandoc remains
an external executable and `weavon_c.dll` is loaded at run time if present.

The unit tests cover Windows CRT-compatible argument quoting (including
quotes, empty arguments, Unicode, and trailing backslashes), command-prefix
parsing, extension case normalization, Pandoc reader-list parsing, the binary
sniff, separate stdout/stderr capture, child exit codes, and forced timeout
termination. The Weavon tests replace the C ABI with in-process fakes and
cover output copying, error propagation, NULL reader for inference, timeout
abandonment (the worker frees its result after the caller gave up), and DLL
discovery. `PandocViewerBinaryTests` loads the built DLL and checks its
exports and metadata.

`PandocViewerStress` is built with the tests but is not registered with CTest,
because it needs a real Pandoc and runs for minutes. It links the production
discovery, mapping, temporary-directory and process modules unmodified and runs
real conversions, then reports handle count, private bytes, temporary-directory
residue and temporary-path uniqueness:

```powershell
build\Release\PandocViewerStress.exe --documents samples --iterations 500 --threads 1
build\Release\PandocViewerStress.exe --documents samples --iterations 400 --threads 4
```

Run two of them at once with `--record <file>` to model two Far instances and
diff the recorded temporary paths; the two sets must not intersect.

Harmless source samples and generated binary documents are in `samples`.
`samples\invalid` holds fixtures that are *meant* to fail: a `.docx` that is not
a ZIP container, and a file with an unsupported extension.

## Implementation and safety notes

- The plugin uses the official Far 3 SDK structures and function pointer
  signatures from `far/plugin.hpp`; it does not declare approximated Far API
  structures.
- `CreateProcessW` is called with an explicit application name, a correct
  Microsoft CRT argument-quoting algorithm, `CREATE_NO_WINDOW`, redirected
  standard streams, and a restricted inherited-handle list. No shell,
  `system`, `_wsystem`, `WinExec`, or `ShellExecuteW` path is used.
- A kill-on-close job object and timeout prevent a hung conversion from
  leaving Pandoc descendants behind where Windows job rules permit it.
- Process, pipe, settings, and temporary handles use RAII. No C++ exception is
  allowed to escape an exported Far entry point.
- Each view uses `%TEMP%\FarPandocViewer\FarPandocViewer-{GUID}`. Only the
  output file and directory created by that invocation are removed.
- A Pandoc exit code of zero is success. Stderr on success is treated as a
  warning and is only logged when diagnostics are enabled.
- The generated output is opened with code page `CP_UTF8` and the original
  document path as the Viewer title.

### Viewer history

The Viewer is opened with `VF_DISABLEHISTORY`. Without it Far records the
temporary path in its viewer history (`Alt+F11`), and that entry outlives the
file it names, so every view would leave a dead `%TEMP%\FarPandocViewer\...`
entry behind. Nothing is lost by suppressing it: the history entry could never
be reopened anyway, and the source document remains reachable through Far's
normal panel and folder history. Far's separate *view position* cache is
governed by the user's own Viewer options and is deliberately not overridden,
because that is a global preference.

## Limitations

- Formatting is converted to text; page layout is not reproduced.
- Images, macros, and embedded objects are not displayed.
- Complex tables may flatten imperfectly.
- Supported inputs depend on the installed Pandoc version or Weavon release.
- PDF is not assumed to be a Pandoc input.
- Legacy Microsoft binary formats may not be supported.
- Password-protected or encrypted documents may fail.
- This is a synchronous MVP: Far waits while the engine converts. The timeout
  prevents a permanent hang, but there is not yet an Esc cancellation dialog.
- Quick View (`Ctrl+Q`) integration is not part of version 0.2.0.

Pandoc Viewer is a read-only text extraction/viewing adapter, not a replacement
for Word, LibreOffice, an EPUB reader, or a page renderer.

## Tested input formats

Every format below was converted through the plugin's own pipeline against
Pandoc 3.6.4 during the stress runs described above.

| Format | Reader | Result |
|---|---|---|
| DOCX | `docx` | converted; also verified interactively in Far's Viewer |
| ODT | `odt` | converted (Unicode filename `日本語テスト.odt`) |
| EPUB | `epub` | converted (filename with spaces) |
| RTF | `rtf` | converted |
| IPYNB | `ipynb` | converted |
| HTML | `html` | converted |
| Markdown | `markdown` | converted |
| RST | `rst` | converted |
| LaTeX | `latex` | converted |
| Org | `org` | converted |
| PPTX | `pptx` | **skipped**: Pandoc 3.6.4 exposes no PPTX *input* reader, so the plugin reports it as unavailable instead of failing mid-conversion |

With the Weavon engine, the CI smoke test (`tests/weavon_smoke.py`) converts
every sample above with Weavon 0.3.0 on each build, **including PPTX**, which
Weavon reads although Pandoc 3.6.4 does not. Weavon rejects the corrupt
`.docx` with `couldn't unpack docx container`.

Negative cases: a `.docx` that is not a ZIP container is reported with Pandoc's
own exit code and `couldn't unpack docx container` diagnostic; a file with an
unmapped extension is refused from the plugins menu, and refused by the binary
sniff when forced through `pview:`.

## Verified development environment

- Windows: 64-bit Windows 11 Pro 25H2, build 10.0.26200
- Far Manager: 3.0.6638.0 x64
- Far SDK header: official generated 3.0.6638 header
- Pandoc: 3.6.4
- Compiler: Microsoft C/C++ 19.29.30159 for x64 (VS 2019 Build Tools)
- CMake: 3.20.21032501-MSVC_2

The copied header's provenance and hash are recorded in `far/README.md`.
