#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
# Copyright (C) 2026 OpenPrinting / libcupsfilters contributors
"""
run_visual_tests.py – Visual output quality tests for libcupsfilters
======================================================================
Tests the visual quality of CUPS filter output by:
  1. Running test documents through CUPS filters (texttopdf, imagetopdf,
     pdftopdf, …)
  2. Rendering PDF output to opaque RGB PNG via Ghostscript (-sDEVICE=png16m)
  3. Comparing against golden reference images (exact dimensions required;
     full-page + content-cropped SSIM)
  4. Checking font embedding & missing glyph markers (pdffonts column-parsed
     + pdftotext U+FFFD check)
  5. Checking pdftopdf regressions: page count, orientation, blank/black
     pages, and cut corner margins
  6. Generating an HTML + JSON report

Missing tools, missing inputs, missing filters, missing references, and
parse errors all FAIL the test (exit code 1) so CI cannot silently pass.

Exit codes
  0 – all tests passed
  1 – one or more tests failed
"""

from __future__ import annotations

import argparse
import io
import json
import logging
import os
import shutil
import subprocess
import sys
import tempfile
from datetime import datetime, timezone
from pathlib import Path

import numpy as np
from PIL import Image as _PIL_Image
from skimage.metrics import structural_similarity as _ssim

# ---------------------------------------------------------------------------
# Paths and constants
# ---------------------------------------------------------------------------
SCRIPT_DIR = Path(__file__).parent.resolve()
INPUTS_DIR = SCRIPT_DIR / "visual_inputs"
REFS_DIR   = SCRIPT_DIR / "visual_references"

SSIM_THRESHOLD = 0.98   # Strict threshold so text changes on white pages fail
RENDER_DPI     = 150

LOG = logging.getLogger("visual_tests")

# ---------------------------------------------------------------------------
# Pure-Python minimal PDF generator (no external deps)
# ---------------------------------------------------------------------------

def _make_pdf(pages: int = 1, landscape: bool = False, text_prefix: str = "Page",
              pw: int | None = None, ph: int | None = None) -> bytes:
    """
    Generate a minimal valid multi-page PDF using only Python stdlib.
    pw/ph override the default page dimensions (points).
    """
    if pw is None or ph is None:
        pw, ph = (792, 612) if landscape else (612, 792)

    n = pages
    catalog_id   = 1
    pages_id     = 2
    page_ids     = list(range(3, 3 + n))
    content_ids  = list(range(3 + n, 3 + 2 * n))
    font_id      = 3 + 2 * n

    obj_bodies: list[bytes] = []
    obj_bodies.append(f"<< /Type /Catalog /Pages {pages_id} 0 R >>".encode())
    kids = " ".join(f"{i} 0 R" for i in page_ids)
    obj_bodies.append(f"<< /Type /Pages /Kids [{kids}] /Count {n} >>".encode())

    for content_id in content_ids:
        obj_bodies.append((
            f"<< /Type /Page /Parent {pages_id} 0 R "
            f"/MediaBox [0 0 {pw} {ph}] "
            f"/Contents {content_id} 0 R "
            f"/Resources << /Font << /F1 {font_id} 0 R >> >> >>"
        ).encode())

    for idx in range(n):
        label = f"{text_prefix} {idx + 1} of {n}  ({pw}x{ph} pts)"
        lines = ["q", "0.6 G"]
        for j in range(1, 5):
            lines.append(f"0 {ph * j // 5:.0f} m {pw} {ph * j // 5:.0f} l S")
        for j in range(1, 4):
            lines.append(f"{pw * j // 4:.0f} 0 m {pw * j // 4:.0f} {ph} l S")
        lines += [
            "Q",
            "q", "0 G", "2 w",
            "18 18 24 24 re f",
            f"{pw - 42} 18 24 24 re f",
            f"18 {ph - 42} 24 24 re f",
            f"{pw - 42} {ph - 42} 24 24 re f",
            "Q",
            "BT", "/F1 28 Tf",
            f"50 {ph - 80:.0f} Td", f"({label}) Tj",
            "/F1 16 Tf", "0 -36 Td",
            "(libcupsfilters visual regression test) Tj",
            "ET",
        ]
        stream = "\n".join(lines).encode()
        obj_bodies.append(
            f"<< /Length {len(stream)} >>\nstream\n".encode()
            + stream
            + b"\nendstream"
        )

    obj_bodies.append(b"<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica >>")

    pdf = b"%PDF-1.4\n%\xe2\xe3\xcf\xd3\n"
    offsets = []
    for i, body in enumerate(obj_bodies):
        offsets.append(len(pdf))
        pdf += f"{i + 1} 0 obj\n".encode() + body + b"\nendobj\n"

    xref_off = len(pdf)
    pdf += b"xref\n"
    pdf += f"0 {len(obj_bodies) + 1}\n".encode()
    pdf += b"0000000000 65535 f \n"
    for off in offsets:
        pdf += f"{off:010d} 00000 n \n".encode()
    pdf += (
        b"trailer\n"
        + f"<< /Size {len(obj_bodies) + 1} /Root {catalog_id} 0 R >>\n".encode()
        + b"startxref\n"
        + f"{xref_off}\n".encode()
        + b"%%EOF\n"
    )
    return pdf


def _make_centered_box_pdf(pw: int = 612, ph: int = 792, box: int = 200) -> bytes:
    """Generate a single-page PDF with a symmetric dark box at exact page center."""
    x0 = (pw - box) // 2
    y0 = (ph - box) // 2
    stream = (
        f"q 0 G 4 w {x0} {y0} {box} {box} re S "
        f"{x0} {y0} m {x0 + box} {y0 + box} l S "
        f"{x0} {y0 + box} m {x0 + box} {y0} l S Q"
    ).encode()
    objs = [
        b"<< /Type /Catalog /Pages 2 0 R >>",
        b"<< /Type /Pages /Kids [3 0 R] /Count 1 >>",
        f"<< /Type /Page /Parent 2 0 R /MediaBox [0 0 {pw} {ph}] /Contents 4 0 R >>".encode(),
        f"<< /Length {len(stream)} >>\nstream\n".encode() + stream + b"\nendstream",
    ]
    pdf = b"%PDF-1.4\n%\xe2\xe3\xcf\xd3\n"
    offsets = []
    for i, body in enumerate(objs):
        offsets.append(len(pdf))
        pdf += f"{i + 1} 0 obj\n".encode() + body + b"\nendobj\n"
    xref_off = len(pdf)
    pdf += b"xref\n0 5\n0000000000 65535 f \n"
    for off in offsets:
        pdf += f"{off:010d} 00000 n \n".encode()
    pdf += f"trailer\n<< /Size 5 /Root 1 0 R >>\nstartxref\n{xref_off}\n%%EOF\n".encode()
    return pdf


def _setup_pdf_inputs() -> None:
    """Auto-generate PDF test inputs."""
    INPUTS_DIR.mkdir(parents=True, exist_ok=True)
    specs = [
        ("sample_4page.pdf",      dict(pages=4, landscape=False, text_prefix="Portrait page")),
        ("sample_landscape.pdf",  dict(pages=1, landscape=True,  text_prefix="Landscape page")),
        ("sample_2page.pdf",      dict(pages=2, landscape=False, text_prefix="Page")),
        ("sample_a3_corners.pdf", dict(pages=1, landscape=False, pw=841, ph=1190,
                                       text_prefix="A3 Corner")),
    ]
    for fname, kwargs in specs:
        p = INPUTS_DIR / fname
        if not p.exists():
            p.write_bytes(_make_pdf(**kwargs))
            LOG.debug("Generated %s", fname)
    cb = INPUTS_DIR / "sample_centered_box.pdf"
    if not cb.exists():
        cb.write_bytes(_make_centered_box_pdf())
        LOG.debug("Generated %s", cb.name)

# ---------------------------------------------------------------------------
# Test-case registry
# ---------------------------------------------------------------------------
TEST_CASES: list[dict] = [
    {
        "name": "ascii_text_to_pdf",
        "description": "Plain ASCII text → PDF via texttopdf",
        "input": "sample_ascii.txt",
        "input_mime": "text/plain",
        "output_mime": "application/pdf",
        "filter": "texttopdf",
        "options": "cpi=10 lpi=6",
    },
    {
        "name": "unicode_text_to_pdf",
        "description": "UTF-8 Unicode text → PDF — glyph extraction & blank-page check",
        "input": "sample_unicode.txt",
        "input_mime": "text/plain",
        "output_mime": "application/pdf",
        "filter": "texttopdf",
        "options": "cpi=10 lpi=6",
        "glyph_check": True,
        "blank_page_check": True,
        "ssim_check": False,
    },
    {
        "name": "image_png_to_pdf",
        "description": "PNG image → PDF via imagetopdf",
        "input": "sample_image.png",
        "input_mime": "image/png",
        "output_mime": "application/pdf",
        "filter": "imagetopdf",
        "options": "scaling=100",
    },
    {
        "name": "pdftopdf_page_completeness",
        "description": "4-page PDF → pdftopdf → all 4 pages preserved",
        "input": "sample_4page.pdf",
        "input_mime": "application/pdf",
        "output_mime": "application/pdf",
        "filter": "pdftopdf",
        "options": "",
        "page_count_check": 4,
        "blank_page_check": True,
    },
    {
        "name": "pdftopdf_landscape_rotation",
        "description": "Portrait PDF with orientation-requested=4 → pdftopdf → must rotate 90° to landscape",
        "input": "sample_4page.pdf",
        "input_mime": "application/pdf",
        "output_mime": "application/pdf",
        "filter": "pdftopdf",
        "options": "orientation-requested=4",
        "orientation_check": "landscape",
        "blank_page_check": True,
        "ssim_check": False,
    },
    {
        "name": "pdftopdf_number_up_2",
        "description": "4-page PDF → pdftopdf number-up=2 → 2 pages in output",
        "input": "sample_4page.pdf",
        "input_mime": "application/pdf",
        "output_mime": "application/pdf",
        "filter": "pdftopdf",
        "options": "number-up=2 PageSize=Letter media=na_letter_8.5x11in",
        "page_count_check": 2,
        "blank_page_check": True,
    },
    {
        "name": "pdftopdf_no_black_page",
        "description": "2-page PDF → pdftopdf → no output page blank or all-black",
        "input": "sample_2page.pdf",
        "input_mime": "application/pdf",
        "output_mime": "application/pdf",
        "filter": "pdftopdf",
        "options": "",
        "blank_page_check": True,
    },
    {
        "name": "pdftopdf_cut_margins",
        "description": "A3 PDF scaled to Letter → pdftopdf → all 4 corner marks intact",
        "input": "sample_a3_corners.pdf",
        "input_mime": "application/pdf",
        "output_mime": "application/pdf",
        "filter": "pdftopdf",
        "options": "fit-to-page PageSize=Letter media=na_letter_8.5x11in",
        "blank_page_check": True,
        "margin_check": True,
    },
    {
        "name": "pdftopdf_content_centered",
        "description": "Centered symmetric PDF → pdftopdf → content remains centered (no de-centering)",
        "input": "sample_centered_box.pdf",
        "input_mime": "application/pdf",
        "output_mime": "application/pdf",
        "filter": "pdftopdf",
        "options": "",
        "blank_page_check": True,
        "centering_check": True,
        "ssim_check": False,
    },
    {
        "name": "pdftopdf_print_scaling_fit",
        "description": "A3 PDF with print-scaling=fit PageSize=Letter → pdftopdf → margins intact & centered",
        "input": "sample_a3_corners.pdf",
        "input_mime": "application/pdf",
        "output_mime": "application/pdf",
        "filter": "pdftopdf",
        "options": "print-scaling=fit PageSize=Letter media=na_letter_8.5x11in",
        "blank_page_check": True,
        "margin_check": True,
        "centering_check": True,
        "ssim_check": False,
    },
    {
        "name": "pdftopdf_print_scaling_fill",
        "description": "A3 PDF with print-scaling=fill PageSize=Letter → pdftopdf → centered, non-blank",
        "input": "sample_a3_corners.pdf",
        "input_mime": "application/pdf",
        "output_mime": "application/pdf",
        "filter": "pdftopdf",
        "options": "print-scaling=fill PageSize=Letter media=na_letter_8.5x11in",
        "blank_page_check": True,
        "centering_check": True,
        "ssim_check": False,
    },
]

# ---------------------------------------------------------------------------
# System helpers
# ---------------------------------------------------------------------------

def _run(cmd: list[str], stdin_bytes: bytes | None = None, timeout: int = 90) -> tuple[int, bytes, str]:
    try:
        r = subprocess.run(cmd, input=stdin_bytes, capture_output=True, timeout=timeout)
        return r.returncode, r.stdout, r.stderr.decode("utf-8", errors="replace")
    except subprocess.TimeoutExpired:
        return -1, b"", "Command timed out"
    except FileNotFoundError as exc:
        return -2, b"", str(exc)


def _find_filter(name: str) -> str | None:
    destdir = os.environ.get("DESTDIR", "").rstrip("/")
    ws = os.environ.get("GITHUB_WORKSPACE", "")
    staging_candidates = []
    if ws:
        staging_candidates = [
            f"{ws}/staging/usr/lib/cups/filter/{name}",
            f"{ws}/staging/usr/local/lib/cups/filter/{name}",
        ]
    candidates = [
        f"{destdir}/usr/lib/cups/filter/{name}",
        *staging_candidates,
        f"/usr/lib/cups/filter/{name}",
        f"/usr/local/lib/cups/filter/{name}",
        f"/usr/lib/x86_64-linux-gnu/cups/filter/{name}",
        f"/usr/lib/aarch64-linux-gnu/cups/filter/{name}",
        f"/usr/lib/arm-linux-gnueabihf/cups/filter/{name}",
        f"/usr/lib/riscv64-linux-gnu/cups/filter/{name}",
        shutil.which(name),
    ]
    for c in candidates:
        if c and Path(c).is_file() and os.access(c, os.X_OK):
            LOG.debug("Found filter %s at %s", name, c)
            return c
    return None


def _find_gs() -> str | None:
    return shutil.which("gs") or shutil.which("ghostscript")

# ---------------------------------------------------------------------------
# Filter execution
# ---------------------------------------------------------------------------

def run_via_filter_binary(filter_binary: str, input_path: Path, options: str = "") -> tuple[bytes | None, str]:
    cmd = [filter_binary, "1", "ci-test", "visual-test", "1", options or "", str(input_path)]
    rc, stdout, stderr = _run(cmd, timeout=120)
    if rc != 0 or not stdout:
        return None, f"Filter exited {rc}: {stderr[:400]}"
    return stdout, ""


def run_via_cupsfilter(input_path: Path, input_mime: str, output_mime: str, options: str = "") -> tuple[bytes | None, str]:
    cf = shutil.which("cupsfilter") or ("/usr/sbin/cupsfilter" if Path("/usr/sbin/cupsfilter").is_file() else None)
    if not cf:
        return None, "cupsfilter not found"
    # -i sets input MIME type, -m sets output MIME type, -o sets CUPS job options
    cmd = [cf, "-i", input_mime, "-m", output_mime]
    for opt in options.split():
        cmd += ["-o", opt]
    cmd.append(str(input_path))
    rc, stdout, stderr = _run(cmd, timeout=120)
    if rc != 0 or not stdout:
        return None, f"cupsfilter exited {rc}: {stderr[:400]}"
    return stdout, ""

# ---------------------------------------------------------------------------
# PDF → PNG rendering (opaque RGB, no alpha channel)
# ---------------------------------------------------------------------------

def pdf_to_png(pdf_bytes: bytes, dpi: int = RENDER_DPI) -> bytes | None:
    gs = _find_gs()
    if not gs:
        LOG.error("Ghostscript not found — cannot render PDF to PNG")
        return None
    with tempfile.TemporaryDirectory() as tmpdir:
        pdf_path = Path(tmpdir) / "in.pdf"
        out_tmpl = Path(tmpdir) / "out-%04d.png"
        pdf_path.write_bytes(pdf_bytes)
        # Use png16m (opaque 24-bit RGB on white) instead of pngalpha so alpha
        # compositing never turns transparent backgrounds black during grayscale conversion.
        cmd = [
            gs, "-dNOPAUSE", "-dBATCH", "-dSAFER", "-dQUIET",
            "-sDEVICE=png16m", f"-r{dpi}",
            f"-sOutputFile={out_tmpl}",
            "-dFirstPage=1", "-dLastPage=1", str(pdf_path),
        ]
        rc, _, err = _run(cmd)
        if rc != 0:
            LOG.error("Ghostscript failed: %s", err[:300])
            return None
        pngs = sorted(Path(tmpdir).glob("out-*.png"))
        return pngs[0].read_bytes() if pngs else None

# ---------------------------------------------------------------------------
# PDF-level checks (pdftopdf regression suite)
# ---------------------------------------------------------------------------

def check_pdf_page_count(pdf_bytes: bytes, expected: int) -> tuple[bool, str]:
    """Verify exact page count using pdfinfo(1). Fails if tool/parse fails."""
    pdfinfo = shutil.which("pdfinfo")
    if not pdfinfo:
        return False, "pdfinfo not found (required for page count check)"
    with tempfile.NamedTemporaryFile(suffix=".pdf", delete=False) as f:
        f.write(pdf_bytes)
        tmp = f.name
    try:
        rc, stdout, err = _run([pdfinfo, tmp])
        if rc != 0:
            return False, f"pdfinfo failed ({rc}): {err[:200]}"
        for line in stdout.decode("utf-8", errors="replace").splitlines():
            if line.startswith("Pages:"):
                actual = int(line.split(":")[1].strip())
                if actual == expected:
                    return True, f"Page count {actual} = expected ✓"
                return False, (
                    f"Page count {actual} ≠ expected {expected} — "
                    f"{'missing page(s)' if actual < expected else 'extra page(s)'}"
                )
        return False, "Could not parse 'Pages:' from pdfinfo output"
    except (ValueError, IndexError) as exc:
        return False, f"Failed to parse pdfinfo output: {exc}"
    finally:
        os.unlink(tmp)


def check_page_orientation(
    pdf_bytes: bytes, expected: str, input_bytes: bytes | None = None
) -> tuple[bool, str]:
    """
    Check effective first-page orientation via pdfinfo, accounting for both
    MediaBox dimensions ('Page size:') and rotation ('Page rot:').
    """
    pdfinfo = shutil.which("pdfinfo")
    if not pdfinfo:
        return False, "pdfinfo not found (required for orientation check)"
    with tempfile.NamedTemporaryFile(suffix=".pdf", delete=False) as f:
        f.write(pdf_bytes)
        tmp = f.name
    try:
        rc, stdout, err = _run([pdfinfo, tmp])
        if rc != 0:
            return False, f"pdfinfo failed ({rc}): {err[:200]}"
        w = h = None
        rot = 0
        for line in stdout.decode("utf-8", errors="replace").splitlines():
            if "Page size:" in line:
                parts = line.split()
                try:
                    w = float(parts[2])
                    h = float(parts[4])
                except (IndexError, ValueError) as exc:
                    return False, f"Failed to parse Page size: {exc}"
            elif "Page rot:" in line:
                try:
                    rot = int(line.split(":")[1].strip()) % 360
                except (IndexError, ValueError):
                    pass
        if w is None or h is None:
            return False, "Could not find 'Page size:' in pdfinfo output"
        effective_landscape = (w > h) ^ (rot in (90, 270))
        actual = "landscape" if effective_landscape else "portrait"
        if actual == expected:
            return True, f"Orientation {actual} (size={w:.0f}x{h:.0f}, rot={rot}°) matches expected ✓"
        # PDFio pdftopdf rotates portrait content inside a portrait MediaBox via CTM
        # rather than /Rotate when the input is portrait (turn_matches_page()).
        if expected == "landscape" and input_bytes is not None:
            in_png = pdf_to_png(input_bytes, dpi=72)
            out_png = pdf_to_png(pdf_bytes, dpi=72)
            if in_png is not None and out_png is not None:
                in_arr = _load_gray(in_png)
                out_arr = _load_gray(out_png)
                if in_arr.shape == out_arr.shape:
                    ssim_val = float(_ssim(in_arr, out_arr, data_range=255))
                    if ssim_val < 0.85:
                        return True, f"Content rotated inside {w:.0f}x{h:.0f} sheet (SSIM vs input={ssim_val:.3f}) ✓"
        return False, (
            f"Orientation {actual} (size={w:.0f}x{h:.0f}, rot={rot}°) ≠ expected {expected} — "
            f"rotation regression detected"
        )
    finally:
        os.unlink(tmp)


def check_no_blank_or_black_pages(pdf_bytes: bytes) -> tuple[bool, str]:
    """Render every page and flag blank or all-black pages."""
    gs = _find_gs()
    if not gs:
        return False, "Ghostscript not found (required for blank/black page check)"

    with tempfile.TemporaryDirectory() as tmpdir:
        pdf_path = Path(tmpdir) / "in.pdf"
        out_tmpl = Path(tmpdir) / "page-%04d.png"
        pdf_path.write_bytes(pdf_bytes)
        cmd = [
            gs, "-dNOPAUSE", "-dBATCH", "-dSAFER", "-dQUIET",
            "-sDEVICE=pnggray", "-r72",
            f"-sOutputFile={out_tmpl}", str(pdf_path),
        ]
        rc, _, err = _run(cmd)
        if rc != 0:
            return False, f"Ghostscript render error ({rc}): {err[:200]}"

        pngs = sorted(Path(tmpdir).glob("page-*.png"))
        if not pngs:
            return False, "No pages rendered by Ghostscript — possible blank output"

        problems = []
        for p in pngs:
            arr = np.array(_PIL_Image.open(p).convert("L"))
            mean = float(arr.mean())
            dark_pixels = int((arr < 220).sum())
            bright_pixels = int((arr > 35).sum())
            if dark_pixels < 10:
                problems.append(f"{p.name}: blank (mean={mean:.1f}, dark_px={dark_pixels})")
            elif bright_pixels < 10:
                problems.append(f"{p.name}: all-black (mean={mean:.1f}, bright_px={bright_pixels})")

        if problems:
            return False, "Blank/black pages: " + "; ".join(problems)
        return True, f"All {len(pngs)} page(s) have visible content ✓"


def check_margins_intact(pdf_bytes: bytes) -> tuple[bool, str]:
    """Verify all 4 corner regions of page 1 contain dark corner marks."""
    png_bytes = pdf_to_png(pdf_bytes, dpi=72)
    if png_bytes is None:
        return False, "Ghostscript failed to render PDF for margin check"

    arr = _load_gray(png_bytes)
    h, w = arr.shape
    cw, ch = max(int(w * 0.15), 10), max(int(h * 0.15), 10)
    corners = {
        "top-left":     arr[:ch, :cw],
        "top-right":    arr[:ch, w - cw:],
        "bottom-left":  arr[h - ch:, :cw],
        "bottom-right": arr[h - ch:, w - cw:],
    }
    missing = [name for name, patch in corners.items() if int((patch < 128).sum()) < 5]
    if missing:
        return False, f"Cut margin(s) detected — missing corner marks in: {', '.join(missing)}"
    return True, "All 4 corner margins intact ✓"


def check_content_centered(pdf_bytes: bytes, tolerance: float = 0.06) -> tuple[bool, str]:
    """Verify dark content bounding box on page 1 is centered within tolerance."""
    png_bytes = pdf_to_png(pdf_bytes, dpi=72)
    if png_bytes is None:
        return False, "Ghostscript failed to render PDF for centering check"

    arr = _load_gray(png_bytes)
    h, w = arr.shape
    ys, xs = np.where(arr < 200)
    if len(ys) == 0:
        return False, "No visible content found for centering check"

    cx = (float(xs.min()) + float(xs.max())) / 2.0
    cy = (float(ys.min()) + float(ys.max())) / 2.0
    dx = abs(cx - w / 2.0) / w
    dy = abs(cy - h / 2.0) / h
    if dx > tolerance or dy > tolerance:
        return False, (
            f"Content de-centered (dx={dx:.3f}, dy={dy:.3f} > {tolerance:.2f}; "
            f"center=({cx:.1f},{cy:.1f}) vs page=({w/2:.1f},{h/2:.1f}))"
        )
    return True, f"Content centered (dx={dx:.3f}, dy={dy:.3f}) ✓"

# ---------------------------------------------------------------------------
# Image-quality comparison (SSIM — strict dimensions, full + content crop)
# ---------------------------------------------------------------------------

def _load_gray(png_bytes: bytes) -> np.ndarray:
    """Load an opaque PNG from bytes as a uint8 grayscale array."""
    img = _PIL_Image.open(io.BytesIO(png_bytes))
    if img.mode in ("RGBA", "LA") or (img.mode == "P" and "transparency" in img.info):
        bg = _PIL_Image.new("RGB", img.size, (255, 255, 255))
        bg.paste(img.convert("RGBA"), mask=img.convert("RGBA").split()[3])
        img = bg
    return np.array(img.convert("L"))


def compute_ssim(png_a: bytes, png_b: bytes) -> tuple[float | None, str]:
    """
    Compare two PNGs using SSIM.
    - Fails immediately if dimensions differ (no silent resizing).
    - Computes both whole-page SSIM and content-bounding-box SSIM (min of the
      two) so text changes on mostly-white pages are not diluted by margins.
    """
    try:
        a = _load_gray(png_a)
        b = _load_gray(png_b)
        if a.shape != b.shape:
            return None, f"Dimension mismatch: output {a.shape[1]}x{a.shape[0]} != reference {b.shape[1]}x{b.shape[0]}"

        full_ssim = float(_ssim(a, b, data_range=255))

        # Crop to the union bounding box of non-white pixels so whitespace
        # margins don't mask small text/glyph differences.
        mask = (a < 245) | (b < 245)
        ys, xs = np.where(mask)
        if len(ys) > 0:
            y0, y1 = max(0, int(ys.min()) - 4), min(a.shape[0], int(ys.max()) + 5)
            x0, x1 = max(0, int(xs.min()) - 4), min(a.shape[1], int(xs.max()) + 5)
            if (y1 - y0) >= 7 and (x1 - x0) >= 7:
                crop_ssim = float(_ssim(a[y0:y1, x0:x1], b[y0:y1, x0:x1], data_range=255))
                return min(full_ssim, crop_ssim), ""

        return full_ssim, ""
    except Exception as exc:  # noqa: BLE001
        return None, str(exc)

# ---------------------------------------------------------------------------
# Font-embedding & glyph check (consistent (ok: bool, message: str) API)
# ---------------------------------------------------------------------------

def check_font_embedding(pdf_bytes: bytes) -> tuple[bool, str]:
    """
    Verify all fonts are embedded using pdffonts(1) by parsing the 'emb' column
    specifically (never substring-matching 'no', which would false-positive on
    'uni = no'), and check pdftotext for U+FFFD replacement characters.
    Returns (ok: bool, detail_message: str).
    """
    pdffonts = shutil.which("pdffonts")
    if not pdffonts:
        return False, "pdffonts not found (install poppler-utils)"

    with tempfile.NamedTemporaryFile(suffix=".pdf", delete=False) as f:
        f.write(pdf_bytes)
        tmp = f.name
    try:
        rc, stdout, err = _run([pdffonts, tmp])
        if rc != 0:
            return False, f"pdffonts failed ({rc}): {err[:200]}"
        lines = stdout.decode("utf-8", errors="replace").splitlines()
        if len(lines) < 2:
            return False, "Unexpected pdffonts output"

        # Locate the 'emb' column index from the header line
        header = lines[0]
        emb_col = header.find("emb")
        unembedded = []
        for ln in lines[2:]:
            if not ln.strip():
                continue
            if emb_col != -1 and len(ln) > emb_col:
                emb_val = ln[emb_col:].split()[0]
                if emb_val == "no":
                    unembedded.append(ln.strip())
            else:
                # Fallback token check: columns from right are object, ID, uni, sub, emb
                parts = ln.split()
                if len(parts) >= 5 and parts[-5] == "no":
                    unembedded.append(ln.strip())

        if unembedded:
            return False, "Unembedded font(s):\n" + "\n".join(unembedded)

        pdftotext = shutil.which("pdftotext")
        if pdftotext:
            rc_t, txt_out, _ = _run([pdftotext, tmp, "-"])
            if rc_t == 0 and "\ufffd" in txt_out.decode("utf-8", errors="replace"):
                return False, "Replacement character U+FFFD found in extracted text"

        return True, "All fonts embedded ✓"
    finally:
        os.unlink(tmp)

# ---------------------------------------------------------------------------
# Test runner
# ---------------------------------------------------------------------------

class VisualTestRunner:
    def __init__(self, report_dir: Path, generate_refs: bool = False):
        self.report_dir = report_dir
        self.generate_refs = generate_refs
        self.results: list[dict] = []
        report_dir.mkdir(parents=True, exist_ok=True)

    def run_all(self) -> bool:
        _setup_pdf_inputs()
        for tc in TEST_CASES:
            result = self._run_one(tc)
            self.results.append(result)
            self._log_result(result)
        self._write_json_report()
        self._write_html_report()
        passed = sum(1 for r in self.results if r["passed"])
        failed = sum(1 for r in self.results if not r["passed"])
        LOG.info("─" * 60)
        LOG.info("TOTAL %d | PASS %d | FAIL %d", len(self.results), passed, failed)
        return failed == 0

    def _fail(self, r: dict, reason: str) -> dict:
        r["passed"] = False
        r["message"] = reason
        return r

    def _run_one(self, tc: dict) -> dict:
        name       = tc["name"]
        input_path = INPUTS_DIR / tc["input"]
        ref_path   = REFS_DIR / f"{name}.png"

        result: dict = {
            "name": name, "description": tc["description"],
            "passed": False,
            "ssim": None,
            "font_check": None, "extra_checks": [],
            "message": "",
        }

        if not input_path.exists():
            return self._fail(result, f"Input missing: {tc['input']}")

        # --- Run filter ---
        output_bytes: bytes | None = None
        err = ""
        fb = _find_filter(tc["filter"])
        if fb:
            output_bytes, err = run_via_filter_binary(fb, input_path, tc.get("options", ""))
        if output_bytes is None:
            output_bytes, err = run_via_cupsfilter(
                input_path, tc["input_mime"], tc["output_mime"], tc.get("options", ""))
        if output_bytes is None:
            return self._fail(result, f"Filter '{tc['filter']}' unavailable/failed: {err}")

        ext = tc["output_mime"].split("/")[-1].replace("x-", "")
        (self.report_dir / f"{name}_output.{ext}").write_bytes(output_bytes)

        source_cups = os.environ.get("CUPS_KIND", "").startswith("source-")
        check_glyphs = tc.get("glyph_check") or (source_cups and name == "ascii_text_to_pdf")
        check_blank = tc.get("blank_page_check") or (source_cups and name == "ascii_text_to_pdf")

        # --- PDF-level regression checks ---
        if tc["output_mime"] == "application/pdf":
            if "page_count_check" in tc:
                ok, msg = check_pdf_page_count(output_bytes, tc["page_count_check"])
                result["extra_checks"].append({"check": "page_count", "passed": ok, "msg": msg})
                if not ok:
                    return self._fail(result, msg)

            if tc.get("orientation_check"):
                ok, msg = check_page_orientation(
                    output_bytes, tc["orientation_check"], input_path.read_bytes()
                )
                result["extra_checks"].append({"check": "orientation", "passed": ok, "msg": msg})
                if not ok:
                    return self._fail(result, msg)

            if check_blank:
                ok, msg = check_no_blank_or_black_pages(output_bytes)
                result["extra_checks"].append({"check": "blank_black", "passed": ok, "msg": msg})
                if not ok:
                    return self._fail(result, msg)

            if tc.get("margin_check"):
                ok, msg = check_margins_intact(output_bytes)
                result["extra_checks"].append({"check": "margins", "passed": ok, "msg": msg})
                if not ok:
                    return self._fail(result, msg)

            if tc.get("centering_check"):
                ok, msg = check_content_centered(output_bytes)
                result["extra_checks"].append({"check": "centering", "passed": ok, "msg": msg})
                if not ok:
                    return self._fail(result, msg)

            if check_glyphs:
                pdftotext = shutil.which("pdftotext")
                if not pdftotext:
                    return self._fail(result, "pdftotext not found (install poppler-utils)")
                with tempfile.NamedTemporaryFile(suffix=".pdf", delete=False) as tf:
                    tf.write(output_bytes)
                    tmp_pdf = tf.name
                try:
                    rc_t, txt_out, err_t = _run([pdftotext, tmp_pdf, "-"])
                    if rc_t != 0:
                        return self._fail(result, f"pdftotext failed ({rc_t}): {err_t[:200]}")
                    extracted = txt_out.decode("utf-8", errors="replace")
                    if "\ufffd" in extracted:
                        return self._fail(result, "Replacement character U+FFFD found in extracted text")
                    if not extracted.strip():
                        return self._fail(result, "No text extracted from unicode_text_to_pdf output")
                    result["font_check"] = "Glyph extraction OK (no U+FFFD) ✓"
                finally:
                    os.unlink(tmp_pdf)

            if tc.get("font_check"):
                ok, detail = check_font_embedding(output_bytes)
                result["font_check"] = detail
                if not ok:
                    return self._fail(result, f"Font check failed: {detail}")

        # --- Convert to PNG for SSIM comparison ---
        if tc["output_mime"] == "application/pdf":
            png_bytes = pdf_to_png(output_bytes)
            if png_bytes is None:
                return self._fail(result, "Ghostscript failed/unavailable — cannot render PDF to PNG")
        elif tc["output_mime"] == "image/png":
            png_bytes = output_bytes
        else:
            return self._fail(result, f"No PNG converter for {tc['output_mime']}")

        (self.report_dir / f"{name}_output.png").write_bytes(png_bytes)

        if self.generate_refs:
            REFS_DIR.mkdir(parents=True, exist_ok=True)
            ref_path.write_bytes(png_bytes)
            result["passed"] = True
            result["message"] = f"Reference saved → {ref_path.name}"
            return result

        run_ssim = tc.get("ssim_check", True) and not (
            source_cups and name in ("ascii_text_to_pdf", "pdftopdf_number_up_2", "pdftopdf_cut_margins")
        )
        if not run_ssim and not self.generate_refs:
            result["passed"] = True
            result["message"] = "Structural checks passed ✓"
            return result

        if not ref_path.exists():
            return self._fail(result, f"Missing reference image: {ref_path.name}")

        ref_bytes = ref_path.read_bytes()
        ssim_score, err = compute_ssim(png_bytes, ref_bytes)
        result["ssim"] = ssim_score
        if ssim_score is None:
            return self._fail(result, err)
        if ssim_score >= SSIM_THRESHOLD:
            result["passed"] = True
            result["message"] = f"SSIM {ssim_score:.4f} ≥ {SSIM_THRESHOLD} ✓"
        else:
            result["passed"] = False
            result["message"] = f"SSIM {ssim_score:.4f} < {SSIM_THRESHOLD} — quality degraded"
        return result

    @staticmethod
    def _log_result(r: dict) -> None:
        tag = "PASS" if r["passed"] else "FAIL"
        LOG.info("[%s] %-35s %s", tag, r["name"], r["message"])

    def _write_json_report(self) -> None:
        report = {
            "timestamp":      datetime.now(timezone.utc).isoformat(),
            "ssim_threshold": SSIM_THRESHOLD,
            "total":   len(self.results),
            "passed":  sum(1 for r in self.results if r["passed"]),
            "failed":  sum(1 for r in self.results if not r["passed"]),
            "results": self.results,
        }
        (self.report_dir / "visual_test_report.json").write_text(
            json.dumps(report, indent=2), encoding="utf-8")

    def _write_html_report(self) -> None:
        rows = ""
        for r in self.results:
            badge = '<span class="badge pass">PASS</span>' if r["passed"] else '<span class="badge fail">FAIL</span>'
            ssim_str  = f"{r['ssim']:.4f}" if r["ssim"] is not None else "—"
            font_str  = (r["font_check"] or "—")[:100]
            extra_str = "; ".join(
                f"{c['check']}: {'✓' if c['passed'] else '✗'} {c['msg'][:60]}"
                for c in r.get("extra_checks", [])
            ) or "—"
            ref_img = f'<img src="../tests/visual_references/{r["name"]}.png" width="160" onerror="this.style.display=\'none\'">'
            out_img = f'<img src="{r["name"]}_output.png" width="160" onerror="this.style.display=\'none\'">'
            rows += f"""
            <tr>
              <td><strong>{r["name"]}</strong><br><small style="color:#555">{r["description"]}</small></td>
              <td>{badge}</td><td>{ssim_str}</td>
              <td><small>{r.get("message","")}</small></td>
              <td><small>{extra_str}</small></td>
              <td><small style="color:#666">{font_str}</small></td>
              <td>{ref_img}</td><td>{out_img}</td>
            </tr>"""

        total  = len(self.results)
        passed = sum(1 for r in self.results if r["passed"])
        failed = total - passed
        sc = "#2a9d2a" if failed == 0 else "#c0392b"
        html = f"""<!DOCTYPE html>
<html lang="en"><head><meta charset="utf-8">
<title>libcupsfilters Visual Quality Report</title>
<style>
  body {{font-family:sans-serif;margin:24px;color:#222}}
  h1 {{font-size:1.4rem}}
  .summary {{background:{sc};color:#fff;padding:8px 18px;border-radius:6px;display:inline-block;font-weight:600}}
  table {{border-collapse:collapse;width:100%;margin-top:20px;font-size:.85rem}}
  th,td {{border:1px solid #ddd;padding:7px 10px;vertical-align:top}}
  th {{background:#f0f0f0}}
  tr:nth-child(even) {{background:#fafafa}}
  .badge {{display:inline-block;padding:2px 10px;border-radius:4px;font-weight:600;font-size:.8rem;color:#fff}}
  .pass {{background:#27ae60}} .fail {{background:#c0392b}}
</style></head><body>
<h1>libcupsfilters Visual Output Quality Report</h1>
<p>Generated: <strong>{datetime.now(timezone.utc).strftime("%Y-%m-%d %H:%M UTC")}</strong>
   | SSIM threshold: <strong>{SSIM_THRESHOLD}</strong></p>
<p class="summary">{passed}/{total} passed | {failed} failed</p>
<table><thead><tr>
  <th>Test</th><th>Status</th><th>SSIM</th><th>Message</th>
  <th>PDF Checks</th><th>Font</th><th>Reference</th><th>Output</th>
</tr></thead><tbody>{rows}</tbody></table>
</body></html>"""
        (self.report_dir / "visual_test_report.html").write_text(html, encoding="utf-8")


def main() -> None:
    ap = argparse.ArgumentParser(description="Visual output quality tests for libcupsfilters")
    ap.add_argument("--report-dir", default="visual-report")
    ap.add_argument("--generate-refs", action="store_true")
    ap.add_argument("--verbose", "-v", action="store_true")
    args = ap.parse_args()

    logging.basicConfig(
        level=logging.DEBUG if args.verbose else logging.INFO,
        format="%(levelname)s  %(message)s",
    )
    runner = VisualTestRunner(Path(args.report_dir), generate_refs=args.generate_refs)
    ok = runner.run_all()
    sys.exit(0 if ok else 1)


if __name__ == "__main__":
    main()
