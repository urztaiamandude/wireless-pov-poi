#!/usr/bin/env python3
"""
Tests for the starter Bank A pattern generator.

Run:
    cd examples
    python3 -m pytest test_starter_bank.py -v
"""

import os
import sys

sys.path.insert(0, os.path.join(os.path.dirname(__file__), "..", "scripts"))

from PIL import Image

from generate_starter_bank import (
    COLUMNS,
    LEDS,
    PATTERN_NAMES,
    check,
    generate,
    pattern_filename,
    pattern_pixel,
    render_pattern,
)

EXPECTED_NAMES = [
    "Nebula Spiral",
    "Aurora Curtain",
    "Checker Orbit",
    "Fire Ring",
    "Split Spin",
    "Starfield",
    "Waveform",
    "Rainbow Strobe",
    "Mandala",
    "Ocean Swell",
    "Sunset Bands",
    "NEBULA Text",
    "Roaring Fire",
]


def test_thirteen_patterns_in_bank_a_order():
    assert PATTERN_NAMES == EXPECTED_NAMES
    assert [pattern_filename(i, n) for i, n in enumerate(PATTERN_NAMES)] == [
        "a01_nebula_spiral.png",
        "a02_aurora_curtain.png",
        "a03_checker_orbit.png",
        "a04_fire_ring.png",
        "a05_split_spin.png",
        "a06_starfield.png",
        "a07_waveform.png",
        "a08_rainbow_strobe.png",
        "a09_mandala.png",
        "a10_ocean_swell.png",
        "a11_sunset_bands.png",
        "a12_nebula_text.png",
        "a13_roaring_fire.png",
    ]


def test_dimensions_are_180x32():
    assert (COLUMNS, LEDS) == (180, 32)
    for name in PATTERN_NAMES:
        img = render_pattern(name)
        assert img.size == (180, 32)
        assert img.mode == "RGB"


def test_pixels_are_valid_rgb():
    for name in PATTERN_NAMES:
        for c in (0, 1, 57, 179):
            for led in (0, 15, 31):
                pixel = pattern_pixel(name, c, led)
                assert len(pixel) == 3
                assert all(isinstance(v, int) and 0 <= v <= 255 for v in pixel)


def test_deterministic(tmp_path):
    first = generate(str(tmp_path / "one"))
    second = generate(str(tmp_path / "two"))
    assert len(first) == 13
    for a, b in zip(first, second):
        with open(a, "rb") as fh:
            bytes_a = fh.read()
        with open(b, "rb") as fh:
            assert fh.read() == bytes_a
    assert check(str(tmp_path / "one")) == []


def test_check_reports_missing_and_stale(tmp_path):
    problems = check(str(tmp_path))
    assert len(problems) == 13
    generate(str(tmp_path))
    stale = tmp_path / "a01_nebula_spiral.png"
    stale.write_bytes(b"not a png")
    problems = check(str(tmp_path))
    assert len(problems) == 1
    assert "a01_nebula_spiral.png" in problems[0]


def test_orientation_top_row_is_led31():
    # Sunset Bands is four horizontal bands, bottom (LED 0) orange to
    # top (LED 31) purple. PNG row 0 must be the top, LED 31, matching
    # the top-row-first POST /api/image convention.
    img = render_pattern("Sunset Bands")
    assert img.getpixel((0, 0)) == (70, 20, 140)    # top row, LED 31
    assert img.getpixel((0, 31)) == (255, 90, 40)   # bottom row, LED 0
    assert pattern_pixel("Sunset Bands", 0, 31) == (70, 20, 140)
    assert pattern_pixel("Sunset Bands", 0, 0) == (255, 90, 40)


def test_column_wraps_for_tiling():
    # The column index wraps at 180 so the image tiles around the spin
    # circle at fixed angular pitch instead of stretching to 360 degrees.
    for name in PATTERN_NAMES:
        for c in (0, 3, 41, 179):
            for led in (0, 11, 31):
                assert pattern_pixel(name, c + COLUMNS, led) == \
                    pattern_pixel(name, c, led)


def test_generated_files_open_at_180x32(tmp_path):
    for path in generate(str(tmp_path)):
        with Image.open(path) as img:
            assert img.size == (180, 32)


def _row_luma(img, png_row):
    return sum(sum(img.getpixel((c, png_row))) for c in range(COLUMNS))


def test_roaring_fire_outer_tips_are_led31():
    # Bank A: LED 0 is the bottom / handle, LED 31 is the top / outer tip.
    # PNG row 0 is LED 31. Roaring Fire puts the dark flame tips and ember
    # specks on that outer edge, and the hot yellow base on LED 0.
    img = render_pattern("Roaring Fire")
    assert _row_luma(img, 31) > _row_luma(img, 0)
    assert pattern_pixel("Roaring Fire", 0, 0) != (0, 0, 0)
    tip_black = 0
    for c in range(COLUMNS):
        if img.getpixel((c, 0)) == (0, 0, 0):
            tip_black += 1
    assert tip_black > COLUMNS // 4


def test_roaring_fire_tiles_horizontally():
    img = render_pattern("Roaring Fire")

    def column_delta(a, b):
        total = 0
        for row in range(LEDS):
            pa = img.getpixel((a, row))
            pb = img.getpixel((b, row))
            total += abs(pa[0] - pb[0]) + abs(pa[1] - pb[1]) + abs(pa[2] - pb[2])
        return total

    neighbor = column_delta(0, 1)
    wrap = column_delta(COLUMNS - 1, 0)
    # A hard cut at the wrap would jump far more than a neighboring column.
    assert wrap < neighbor * 4 + 500
