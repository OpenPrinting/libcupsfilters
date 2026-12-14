#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
# Copyright (C) 2026 OpenPrinting / libcupsfilters contributors
"""
generate_references.py – Reproducible golden input & reference generator
========================================================================
Generates all synthetic test input files in tests/visual_inputs/ and all
golden reference PNGs in tests/visual_references/ using only Free and Open
Source Software (Python stdlib, CUPS filters, and Ghostscript).

Usage
-----
  cd /path/to/libcupsfilters
  python3 tests/generate_references.py
"""

from __future__ import annotations

import logging
import os
import struct
import subprocess
import sys
import zlib
from pathlib import Path

LOG = logging.getLogger("gen_refs")
logging.basicConfig(level=logging.INFO, format="%(levelname)s  %(message)s")

SCRIPT_DIR = Path(__file__).parent.resolve()
INPUTS_DIR = SCRIPT_DIR / "visual_inputs"
REFS_DIR   = SCRIPT_DIR / "visual_references"

ASCII_DOC = """\
LibcupsFilters Visual Test — ASCII Sample
==========================================

This document verifies that texttopdf converts plain text to PDF
without layout or glyph regressions.

Alphabet  : ABCDEFGHIJKLMNOPQRSTUVWXYZ abcdefghijklmnopqrstuvwxyz
Digits    : 0 1 2 3 4 5 6 7 8 9
Symbols   : ! @ # $ % ^ & * ( ) _ + - = [ ] { } | ; : , . < > / ?
Sentence  : The quick brown fox jumps over the lazy dog.
Long line : Pack my box with five dozen liquor jugs. How vexingly quick daft zebras jump!

Columns test:
  Name            Value       Unit
  ────────────    ────────    ────
  line_pitch      6           lpi
  char_pitch      10          cpi
  page_width      612         points
  page_height     792         points

End of ASCII test document.
"""

UNICODE_DOC = """\
LibcupsFilters Visual Test — Unicode / Multi-Script Sample
===========================================================

This document tests multi-script Unicode support in texttopdf.
A regression (issue #224) causes characters outside the base
font's charset to be printed as empty .notdef boxes.

If this file is converted correctly, every line below should be
fully visible with real characters — no empty squares.

Latin-1 Supplement
  Ä Ö Ü ä ö ü ß  é è ê ë  à â ç  ñ Ñ  ø Ø  å Å  æ Æ

Latin Extended-A / B
  Ā ā  Ć ć  Č č  Ď ď  Ě ě  Ğ ğ  Ħ ħ  Ĩ ĩ  Ĺ ĺ  Ń ń  Ő ő  Ř ř  Ś ś  Ť ť  Ű ű  Ź ź

Greek
  Α Β Γ Δ Ε Ζ Η Θ Ι Κ Λ Μ Ν Ξ Ο Π Ρ Σ Τ Υ Φ Χ Ψ Ω
  α β γ δ ε ζ η θ ι κ λ μ ν ξ ο π ρ σ τ υ φ χ ψ ω

Cyrillic
  А Б В Г Д Е Ё Ж З И Й К Л М Н О П Р С Т У Ф Х Ц Ч Ш Щ Ъ Ы Ь Э Ю Я
  а б в г д е ё ж з и й к л м н о п р с т у ф х ц ч ш щ ъ ы ь э ю я

Currency & Math symbols
  € £ ¥ ¢ ¤  ± × ÷ √ ∞ ≈ ≠ ≤ ≥  ∑ ∏ ∂ ∫  °  ½ ¼ ¾

Arrows & Misc
  → ← ↑ ↓ ↔  ⇒ ⇐ ⇑ ⇓  ✓ ✗ ✦ ★ ♦ ♠ ♣ ♥  © ® ™

End of Unicode test document.
"""


def _make_sample_png() -> None:
    """Create a synthetic 400x300 RGB PNG using only Python stdlib (struct + zlib)."""
    png_path = INPUTS_DIR / "sample_image.png"
    if png_path.exists():
        LOG.info("sample_image.png already exists — skipping")
        return

    w, h = 400, 300
    bars = [(255, 0, 0), (0, 200, 0), (0, 0, 255), (255, 220, 0)]

    def _chunk(ctype: bytes, data: bytes) -> bytes:
        c = ctype + data
        return struct.pack(">I", len(data)) + c + struct.pack(">I", zlib.crc32(c) & 0xFFFFFFFF)

    raw = bytearray()
    for y in range(h):
        raw.append(0)  # PNG filter type 0 (None)
        for x in range(w):
            if y < 60:
                r, g, b = bars[min(x * 4 // w, 3)]
            else:
                r, g, b = int(255 * x / w), int(200 * y / h), 128
            raw.extend((r, g, b))

    ihdr = struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0)
    with open(png_path, "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n")
        f.write(_chunk(b"IHDR", ihdr))
        f.write(_chunk(b"IDAT", zlib.compress(bytes(raw), 6)))
        f.write(_chunk(b"IEND", b""))
    LOG.info("Generated %s (%dx%d)", png_path.name, w, h)


def _create_inputs() -> None:
    INPUTS_DIR.mkdir(parents=True, exist_ok=True)

    ascii_path = INPUTS_DIR / "sample_ascii.txt"
    if not ascii_path.exists():
        ascii_path.write_text(ASCII_DOC, encoding="utf-8")
        LOG.info("Created %s", ascii_path.name)

    uni_path = INPUTS_DIR / "sample_unicode.txt"
    if not uni_path.exists():
        uni_path.write_text(UNICODE_DOC, encoding="utf-8")
        LOG.info("Created %s", uni_path.name)

    _make_sample_png()


def main() -> None:
    LOG.info("Step 1/2 — Creating synthetic test input files…")
    _create_inputs()

    LOG.info("Step 2/2 — Running filters and saving reference PNGs…")
    script = SCRIPT_DIR / "run_visual_tests.py"
    cmd = [sys.executable, str(script), "--generate-refs", "--verbose"]
    result = subprocess.run(cmd, cwd=SCRIPT_DIR.parent)
    if result.returncode != 0:
        LOG.error("Reference generation failed (exit %d).", result.returncode)
        sys.exit(result.returncode)

    refs = sorted(REFS_DIR.glob("*.png"))
    LOG.info("Generated %d reference image(s) in %s", len(refs), REFS_DIR)


if __name__ == "__main__":
    main()
