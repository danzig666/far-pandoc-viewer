"""Smoke test for a built weavon_c.dll, using the same C ABI the plugin uses.

Usage: python weavon_smoke.py <path to weavon_c.dll> <samples directory>

Checks that the exports exist, that the WeavonResult and WeavonConvertOptions
layouts mirrored in src/weavon.hpp round-trip, and converts every mapped sample
to plain text in Pandoc-compatible mode, exactly as the plugin does: with
weavon_convert_ex, a timeout and a cancel token when the DLL has them
(Weavon 0.3.0+), otherwise with weavon_convert. Failures on core formats fail
the run; the rest are reported as warnings.
"""

import ctypes
import pathlib
import sys

OK, MODE_COMPAT = 0, 1
ERR_CANCELLED, ERR_TIMEOUT = 5, 6
STATUS = {0: "OK", 1: "invalid argument", 2: "conversion error", 3: "panic", 4: "invalid UTF-8",
          5: "cancelled", 6: "timed out"}
OPTIONS_SIZE = 64  # sizeof(WeavonConvertOptions) asserted in src/weavon.hpp

# Same extension -> reader table as src/filetypes.cpp.
READERS = {
    ".docx": "docx", ".odt": "odt", ".epub": "epub", ".rtf": "rtf", ".pptx": "pptx",
    ".ipynb": "ipynb", ".html": "html", ".htm": "html", ".md": "markdown",
    ".markdown": "markdown", ".rst": "rst", ".tex": "latex", ".latex": "latex", ".org": "org",
}
CORE = {"docx", "odt", "epub", "html", "markdown"}


class WeavonResult(ctypes.Structure):
    _fields_ = [
        ("status", ctypes.c_int32),
        ("data", ctypes.POINTER(ctypes.c_uint8)),
        ("len", ctypes.c_size_t),
        ("error", ctypes.c_char_p),
    ]


class WeavonConvertOptions(ctypes.Structure):
    _fields_ = [
        ("struct_size", ctypes.c_size_t),
        ("mode", ctypes.c_int32),
        ("main_content", ctypes.c_int32),
        ("clean", ctypes.c_int32),
        ("base_url", ctypes.c_char_p),
        ("timeout_ms", ctypes.c_uint64),
        ("cancel_token", ctypes.c_void_p),
        ("standalone", ctypes.c_uint8),
        ("table_of_contents", ctypes.c_uint8),
        ("reserved", ctypes.c_uint8 * 6),
        ("math_method", ctypes.c_char_p),
    ]


def has(lib, name: str) -> bool:
    try:
        getattr(lib, name)
        return True
    except AttributeError:
        return False


def main() -> int:
    # Sample names include Hungarian and Japanese; the Windows console code page
    # (cp1252 on the runners) cannot encode them.
    sys.stdout.reconfigure(encoding="utf-8", errors="replace")
    dll_path, samples = pathlib.Path(sys.argv[1]).resolve(), pathlib.Path(sys.argv[2])
    lib = ctypes.CDLL(str(dll_path))

    lib.weavon_version.restype = ctypes.c_char_p
    lib.weavon_convert.restype = WeavonResult
    lib.weavon_convert.argtypes = [ctypes.c_void_p, ctypes.c_size_t, ctypes.c_char_p, ctypes.c_char_p, ctypes.c_int32]
    lib.weavon_result_free.argtypes = [ctypes.POINTER(WeavonResult)]
    lib.weavon_result_free.restype = None

    print("Weavon", lib.weavon_version().decode())
    failures, warnings = [], []

    def take(result):
        try:
            text = ctypes.string_at(result.data, result.len).decode("utf-8") if result.data else ""
            error = result.error.decode("utf-8", "replace") if result.error else ""
            return result.status, text, error
        finally:
            lib.weavon_result_free(ctypes.byref(result))

    modern = all(has(lib, name) for name in (
        "weavon_convert_ex", "weavon_convert_options_default", "weavon_list_input_formats",
        "weavon_cancel_token_new", "weavon_cancel_token_cancel", "weavon_cancel_token_free"))
    print("API:", "0.3.0+ (convert_ex, timeout, cancel token, format list)" if modern else "0.2.0 (weavon_convert only)")

    if modern:
        lib.weavon_convert_options_default.restype = WeavonConvertOptions
        lib.weavon_convert_ex.restype = WeavonResult
        lib.weavon_convert_ex.argtypes = [ctypes.c_void_p, ctypes.c_size_t, ctypes.c_char_p, ctypes.c_char_p,
                                          ctypes.POINTER(WeavonConvertOptions)]
        lib.weavon_list_input_formats.restype = WeavonResult
        lib.weavon_list_input_formats.argtypes = [ctypes.c_int32]
        lib.weavon_cancel_token_new.restype = ctypes.c_void_p
        lib.weavon_cancel_token_cancel.argtypes = [ctypes.c_void_p]
        lib.weavon_cancel_token_free.argtypes = [ctypes.c_void_p]

        defaults = lib.weavon_convert_options_default()
        if defaults.struct_size != OPTIONS_SIZE or ctypes.sizeof(WeavonConvertOptions) != OPTIONS_SIZE:
            failures.append(f"WeavonConvertOptions size: DLL {defaults.struct_size}, expected {OPTIONS_SIZE}")

        status, listing, error = take(lib.weavon_list_input_formats(MODE_COMPAT))
        readers = set(listing.split())
        print(f"Input readers (compat mode): {len(readers)}")
        if status != OK or not readers:
            failures.append(f"weavon_list_input_formats: {STATUS.get(status, status)} {error}")
        for reader in sorted(set(READERS.values())):
            if reader not in readers:
                (failures if reader in CORE else warnings).append(f"reader '{reader}' missing from the format list")

    def convert(data: bytes, reader: str, token=None, timeout_ms: int = 60000):
        buffer = ctypes.create_string_buffer(data, len(data))
        if not modern:
            return take(lib.weavon_convert(buffer, len(data), reader.encode(), b"plain", MODE_COMPAT))
        options = lib.weavon_convert_options_default()
        options.mode = MODE_COMPAT
        options.timeout_ms = timeout_ms
        own = token is None
        token = lib.weavon_cancel_token_new() if own else token
        options.cancel_token = token
        try:
            return take(lib.weavon_convert_ex(buffer, len(data), reader.encode(), b"plain", ctypes.byref(options)))
        finally:
            if own:
                lib.weavon_cancel_token_free(token)

    status, text, _ = convert(b"# Hello\n\nWorld *text*.\n", "markdown")
    if status != OK or "Hello" not in text or "World" not in text:
        failures.append(f"inline markdown round-trip: status={status} text={text!r}")

    for path in sorted(p for p in samples.rglob("*") if p.is_file() and p.parent.name != "invalid"):
        reader = READERS.get(path.suffix.lower())
        if not reader:
            continue
        status, text, error = convert(path.read_bytes(), reader)
        label = f"{path.relative_to(samples)} [{reader}]"
        if status == OK and text.strip():
            print(f"  ok    {label}: {len(text)} chars")
            continue
        message = f"{label}: {STATUS.get(status, status)} {error[:200]}".rstrip()
        print(f"  FAIL  {message}")
        (failures if reader in CORE else warnings).append(message)

    corrupt = samples / "invalid" / "corrupt.docx"
    if corrupt.exists():
        status, _, error = convert(corrupt.read_bytes(), "docx")
        print(f"  corrupt.docx -> {STATUS.get(status, status)}: {error[:120]}")
        if status == OK:
            warnings.append("corrupt.docx was accepted")

    if modern:
        token = lib.weavon_cancel_token_new()
        lib.weavon_cancel_token_cancel(token)
        status, _, error = convert(b"# cancelled before start\n", "markdown", token=token)
        lib.weavon_cancel_token_free(token)
        print(f"  pre-cancelled token -> {STATUS.get(status, status)}")
        if status != ERR_CANCELLED:
            failures.append(f"pre-cancelled token gave {STATUS.get(status, status)}, expected cancelled")

    for message in warnings:
        print(f"::warning title=Weavon smoke::{message}")
    for message in failures:
        print(f"::error title=Weavon smoke::{message}")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
