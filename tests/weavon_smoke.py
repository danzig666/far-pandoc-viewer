"""Smoke test for a built weavon_c.dll, using the same C ABI the plugin uses.

Usage: python weavon_smoke.py <path to weavon_c.dll> <samples directory>

Checks that the exports exist, that the WeavonResult layout mirrored in
src/weavon.hpp round-trips, and converts every mapped sample to plain text in
Pandoc-compatible mode, exactly as the plugin does. Failures on core formats
fail the run; the rest are reported as warnings.
"""

import ctypes
import pathlib
import sys

OK, MODE_COMPAT = 0, 1
STATUS = {0: "OK", 1: "invalid argument", 2: "conversion error", 3: "panic", 4: "invalid UTF-8"}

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

    def convert(data: bytes, reader: str):
        buffer = ctypes.create_string_buffer(data, len(data))
        result = lib.weavon_convert(buffer, len(data), reader.encode(), b"plain", MODE_COMPAT)
        try:
            text = ctypes.string_at(result.data, result.len).decode("utf-8") if result.data else ""
            error = result.error.decode("utf-8", "replace") if result.error else ""
            return result.status, text, error
        finally:
            lib.weavon_result_free(ctypes.byref(result))

    failures, warnings = [], []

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

    for message in warnings:
        print(f"::warning title=Weavon smoke::{message}")
    for message in failures:
        print(f"::error title=Weavon smoke::{message}")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
