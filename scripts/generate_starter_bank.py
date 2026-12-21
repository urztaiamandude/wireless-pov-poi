#!/usr/bin/env python3
"""Generate the Nebula Poi starter pattern bank (Bank A, 13 patterns).

Each pattern is a 180-column x 32-LED image. The patterns are defined by
the formulas in this file, so the PNGs are reproducible from text source
and are not checked in. The web UI Pattern Library
(``firmware/esp32_firmware/webui/starterBank.ts``) mirrors these formulas
and renders the same patterns procedurally in the browser, so uploading
from the UI and uploading a generated PNG give the same picture.

Treating each pattern as an image the performer picks and uploads is
inspired by Open Pixel Poi (Mitch Lustig, GPL-3.0). No Open Pixel Poi
source is copied. https://github.com/Mitchlol/Open-Pixel-Poi

Orientation: ``pattern_pixel(name, column, row)`` takes ``row`` as the LED
index, 0 = LED 0 (bottom of the image along the strip) and 31 = LED 31
(top). The PNGs are written top row first, so PNG row 0 is LED 31 and
PNG row 31 is LED 0. That matches ``POST /api/image`` (raw RGB, top row
first; the ESP32 scaler flips once so the top row lands on LED 31) and
``povImage.createRawRGB`` in the web UI. Do not flip again.

Columns tile: the column index wraps at 180, so a pattern repeats around
the spin circle at the fixed angular pitch instead of stretching across
360 degrees (leash poi geometry, see AGENTS.md).

Usage:
    python3 scripts/generate_starter_bank.py [--output-dir DIR] [--check]

Default output: pattern_images/starter_bank/a01_nebula_spiral.png, ...
``--check`` writes nothing and exits non-zero if any expected PNG is
missing or differs from a fresh render.

Requires: Pillow (pip install Pillow). Roaring Fire also needs NumPy.
"""

from __future__ import annotations

import argparse
import io
import math
import os
import sys

try:
    from PIL import Image
except ImportError:
    print("Error: Pillow is required.  Install with:  pip install Pillow",
          file=sys.stderr)
    sys.exit(1)

try:
    import numpy as np
except ImportError:
    print("Error: NumPy is required.  Install with:  pip install numpy",
          file=sys.stderr)
    sys.exit(1)

COLUMNS = 180
LEDS = 32

# Bank A slots A1-A13, in order. Filenames are derived from the names.
PATTERN_NAMES = [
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

ROARING_FIRE_SEED = 312

Rgb = tuple[int, int, int]


def _hsv(h: float, s: float = 1.0, v: float = 1.0) -> Rgb:
    h %= 1.0
    i = int(h * 6)
    f = h * 6 - i
    p = v * (1 - s)
    q = v * (1 - f * s)
    t = v * (1 - (1 - f) * s)
    r, g, b = [(v, t, p), (q, v, p), (p, v, t),
               (p, q, v), (t, p, v), (v, p, q)][i % 6]
    return (int(r * 255), int(g * 255), int(b * 255))


def _scale(color: Rgb, k: float) -> Rgb:
    k = max(0.0, min(1.0, k))
    return (int(color[0] * k), int(color[1] * k), int(color[2] * k))


def _mix(a: Rgb, b: Rgb, k: float) -> Rgb:
    return (int(a[0] + (b[0] - a[0]) * k),
            int(a[1] + (b[1] - a[1]) * k),
            int(a[2] + (b[2] - a[2]) * k))


def _star_brightness(column: int, row: int) -> float:
    """Deterministic starfield hash, mirrored in starterBank.ts.

    A 32-bit integer hash (splitmix-style finalizer) so Python and
    TypeScript produce identical stars without sharing a PRNG. About
    4.5% of pixels are stars, matching the original 260-star sheet.
    """
    h = (column * LEDS + row + 7) & 0xFFFFFFFF
    h = ((h ^ (h >> 16)) * 0x45D9F3B) & 0xFFFFFFFF
    h = ((h ^ (h >> 16)) * 0x45D9F3B) & 0xFFFFFFFF
    h = (h ^ (h >> 16)) & 0xFFFFFFFF
    if h % 1000 >= 45:
        return 0.0
    return 0.35 + 0.65 * ((h // 1000) % 1000) / 999.0


def _periodic_fbm(
    X: np.ndarray,
    Y: np.ndarray,
    rng: np.random.Generator,
    base_fx: int = 10,
    octaves: int = 5,
    lacunarity: float = 2.0,
    gain: float = 0.55,
    shear_range: float = 2.0,
    ridged: bool = False,
) -> np.ndarray:
    """Seamless horizontal fBm. ``X`` is radians in ``[0, 2*pi)``.

    Horizontal frequencies stay integers so the field tiles when the
    column index wraps. Non-ridged octaves are mapped to ``[0, 1]`` so
    a later ``fbm - 0.5`` is a signed domain warp. Ridged octaves use
    ``(1 - abs(layer)) ** 2`` on the raw ``[-1, 1]`` layer.
    """
    value = np.zeros_like(X, dtype=np.float64)
    amp = 1.0
    amp_sum = 0.0
    fx = int(base_fx)
    for octave in range(octaves):
        layer = np.zeros_like(X, dtype=np.float64)
        jitter = max(1, fx // 4)
        for _ in range(4):
            f_offset = int(rng.integers(-jitter, jitter + 1))
            f_actual = max(1, fx + f_offset)
            px = float(rng.uniform(0.0, 2.0 * np.pi))
            py = float(rng.uniform(0.0, 2.0 * np.pi))
            shear = float(rng.uniform(-shear_range, shear_range))
            fy = 2.5 * (lacunarity ** octave)
            layer += np.sin(f_actual * X + shear * Y + px) * np.cos(fy * Y + py)
        layer /= 4.0
        if ridged:
            layer = (1.0 - np.abs(layer)) ** 2
        else:
            layer = (layer + 1.0) * 0.5
        value += amp * layer
        amp_sum += amp
        amp *= gain
        fx = int(fx * lacunarity)
    return value / amp_sum


def _render_roaring_fire_rgb() -> np.ndarray:
    """180x32 Roaring Fire, numpy row 0 = outer tip (LED 31).

    ``y = 0`` is the outer flame tip and ``y = 1`` is the handle base.
    Bank A stores LED 0 at the bottom of the strip (handle / inner) and
    LED 31 at the top (outer), so this grid is already top-row-first.
    """
    x = np.linspace(0.0, 2.0 * np.pi, COLUMNS, endpoint=False)
    y = np.linspace(0.0, 1.0, LEDS)
    grid_x, grid_y = np.meshgrid(x, y)
    rng = np.random.default_rng(ROARING_FIRE_SEED)
    warp_1 = (
        _periodic_fbm(grid_x, grid_y, rng, base_fx=6, octaves=3, shear_range=2.5)
        - 0.5
    ) * 0.6 * (1.0 - grid_y)
    warp_2 = (
        _periodic_fbm(
            grid_x + warp_1, grid_y, rng, base_fx=12, octaves=3, shear_range=4.0
        )
        - 0.5
    ) * 0.3 * (1.0 - grid_y)
    warped_x = grid_x + warp_1 + warp_2
    n_main = _periodic_fbm(
        warped_x,
        grid_y,
        rng,
        base_fx=11,
        octaves=5,
        gain=0.6,
        shear_range=4.5,
        ridged=True,
    )
    heat = (
        (n_main * 1.35)
        - ((1.0 - grid_y) ** 0.95) * 0.95
        + (grid_y ** 2.2) * 0.65
    )
    heat = np.power(np.clip(heat, 0.0, 1.0), 1.15)

    spark_rng = np.random.default_rng(ROARING_FIRE_SEED + 55)
    spark_rows = max(1, LEDS // 3)
    for _ in range(22):
        spark_x = int(spark_rng.integers(0, COLUMNS))
        spark_y = int(spark_rng.integers(0, spark_rows))
        heat[spark_y, spark_x] = max(
            float(heat[spark_y, spark_x]),
            float(spark_rng.uniform(0.65, 1.0)),
        )

    gamma = 1.85
    red = np.clip((heat - 0.04) / 0.30, 0.0, 1.0)
    green = np.clip((heat - 0.28) / 0.48, 0.0, 1.0)
    blue = np.clip((heat - 0.72) / 0.28, 0.0, 1.0)
    rgb = np.zeros((LEDS, COLUMNS, 3), dtype=np.uint8)
    rgb[..., 0] = np.clip(red ** (gamma * 0.85) * 255.0, 0.0, 255.0).astype(np.uint8)
    rgb[..., 1] = np.clip(green ** (gamma * 1.05) * 255.0, 0.0, 255.0).astype(np.uint8)
    rgb[..., 2] = np.clip(blue ** (gamma * 1.15) * 255.0, 0.0, 255.0).astype(np.uint8)
    rgb[heat < 0.05] = 0
    return rgb


_ROARING_FIRE_RGB: np.ndarray | None = None


def _roaring_fire_pixel(column: int, led: int) -> Rgb:
    """LED ``led`` (0 bottom / handle, 31 top / outer tip), column wrapped."""
    global _ROARING_FIRE_RGB
    if _ROARING_FIRE_RGB is None:
        _ROARING_FIRE_RGB = _render_roaring_fire_rgb()
    # Numpy row 0 is the outer tip, which is LED 31.
    pixel = _ROARING_FIRE_RGB[LEDS - 1 - led, column % COLUMNS]
    return (int(pixel[0]), int(pixel[1]), int(pixel[2]))


_FONT = {
    "N": ["10001", "11001", "10101", "10011", "10001", "10001", "10001"],
    "E": ["11111", "10000", "11110", "10000", "11110", "10000", "11111"],
    "B": ["11110", "10001", "11110", "10001", "10001", "10001", "11110"],
    "U": ["10001", "10001", "10001", "10001", "10001", "10001", "01110"],
    "L": ["10000", "10000", "10000", "10000", "10000", "10000", "11111"],
    "A": ["01110", "10001", "10001", "11111", "10001", "10001", "10001"],
    " ": ["00000"] * 7,
}


def pattern_pixel(name: str, column: int, row: int) -> Rgb:
    """RGB for one pixel. ``row`` is the LED index: 0 bottom, 31 top.

    ``column`` wraps at COLUMNS, so the pattern tiles seamlessly in the
    sense that column COLUMNS is column 0 again.
    """
    c = column % COLUMNS
    r = row
    t = c / COLUMNS
    u = r / (LEDS - 1)  # 0 at LED 0 (inner/bottom), 1 at LED 31 (outer/top)

    if name == "Nebula Spiral":
        v = (math.sin((t * 3 - u * 2.2) * 2 * math.pi) + 1) / 2
        return _mix((20, 0, 60), _hsv(0.75 - 0.25 * v), v ** 1.5)
    if name == "Aurora Curtain":
        v = (math.sin((t * 5 + math.sin(u * 3) * 0.3) * 2 * math.pi) + 1) / 2
        return _scale(_mix((0, 255, 170), (0, 80, 255), u),
                      0.25 + 0.75 * v * (1 - u * 0.4))
    if name == "Checker Orbit":
        return (255, 180, 0) if ((c // 10) + (r // 4)) % 2 else (30, 0, 80)
    if name == "Fire Ring":
        v = (math.sin(t * 2 * math.pi * 7 + u * 9)
             + math.sin(t * 2 * math.pi * 13 - u * 5)) / 4 + 0.5
        return _mix((120, 10, 0), (255, 200, 40),
                    max(0.0, min(1.0, v * (1.2 - u * 0.5))))
    if name == "Split Spin":
        return _hsv(t * 2) if u < 0.5 else _hsv(t * 2 + 0.5)
    if name == "Starfield":
        s = _star_brightness(c, r)
        return _scale((200, 220, 255), s) if s else (5, 5, 25)
    if name == "Waveform":
        center = 0.5 + 0.32 * math.sin(t * 2 * math.pi * 3)
        return _scale((0, 255, 220), max(0.0, 1 - abs(u - center) * 7))
    if name == "Rainbow Strobe":
        return _hsv(u * 0.85) if (c // 6) % 2 == 0 else (0, 0, 0)
    if name == "Mandala":
        v = abs(math.sin(t * 2 * math.pi * 6 + u * math.pi * 2))
        ring = 1.0 if int(u * 8) % 2 == 0 else 0.35
        return _scale(_hsv(0.08 + u * 0.25), v * ring)
    if name == "Ocean Swell":
        v = (math.sin((t * 4 + u * 1.5) * 2 * math.pi) + 1) / 2
        return _mix((0, 20, 90), (0, 220, 255), v)
    if name == "Sunset Bands":
        bands = [(255, 90, 40), (255, 160, 60), (200, 40, 120), (70, 20, 140)]
        return bands[min(3, int(u * 4))]
    if name == "NEBULA Text":
        # 5x7 block letters, word is 42 columns at 1x, drawn at 2x.
        # Rows 6..25 (LED indices) carry the glyphs, top of glyph at
        # the outer LEDs. The word repeats within the 180 columns and
        # is cut at the wrap, like any image wider than one tile.
        word = "NEBULA "
        cc = (c // 2) % 42
        ch = word[cc // 6]
        cx = cc % 6
        if 6 <= r <= 25 and cx < 5:
            font_row = int((25 - r) / 20 * 7)
            if _FONT[ch][font_row][cx] == "1":
                return _hsv(t + 0.55)
        return (8, 0, 20)
    if name == "Roaring Fire":
        return _roaring_fire_pixel(c, r)
    raise ValueError(f"unknown starter pattern: {name!r}")


def pattern_filename(index: int, name: str) -> str:
    """``a01_nebula_spiral.png`` for slot A1, and so on."""
    slug = name.lower().replace(" ", "_")
    return f"a{index + 1:02d}_{slug}.png"


def render_pattern(name: str) -> Image.Image:
    """Render one pattern as a 180x32 RGB image, top row = LED 31."""
    img = Image.new("RGB", (COLUMNS, LEDS))
    pixels = img.load()
    for c in range(COLUMNS):
        for led in range(LEDS):
            # PNG row 0 is the top of the picture, which is LED 31.
            pixels[c, LEDS - 1 - led] = pattern_pixel(name, c, led)
    return img


def _png_bytes(img: Image.Image) -> bytes:
    buf = io.BytesIO()
    img.save(buf, format="PNG")
    return buf.getvalue()


def generate(output_dir: str) -> list[str]:
    """Write all Bank A PNGs to ``output_dir``; return the paths written."""
    os.makedirs(output_dir, exist_ok=True)
    written = []
    for i, name in enumerate(PATTERN_NAMES):
        path = os.path.join(output_dir, pattern_filename(i, name))
        with open(path, "wb") as fh:
            fh.write(_png_bytes(render_pattern(name)))
        written.append(path)
    return written


def check(output_dir: str) -> list[str]:
    """Return a list of problems with the PNGs in ``output_dir``."""
    problems = []
    for i, name in enumerate(PATTERN_NAMES):
        path = os.path.join(output_dir, pattern_filename(i, name))
        if not os.path.isfile(path):
            problems.append(f"missing: {path}")
            continue
        with open(path, "rb") as fh:
            if fh.read() != _png_bytes(render_pattern(name)):
                problems.append(f"differs from a fresh render: {path}")
    return problems


def main(argv: list[str] | None = None) -> int:
    repo_root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    parser = argparse.ArgumentParser(
        description="Generate the Nebula Poi starter Bank A pattern PNGs.")
    parser.add_argument(
        "--output-dir",
        default=os.path.join(repo_root, "pattern_images", "starter_bank"),
        help="where to write the PNGs "
             "(default: pattern_images/starter_bank/ in the repo)")
    parser.add_argument(
        "--check", action="store_true",
        help="write nothing; exit non-zero if a PNG is missing or stale")
    args = parser.parse_args(argv)

    if args.check:
        problems = check(args.output_dir)
        for problem in problems:
            print(problem, file=sys.stderr)
        if problems:
            return 1
        print(f"OK: {len(PATTERN_NAMES)} starter bank PNGs in "
              f"{args.output_dir} match the generator")
        return 0

    for path in generate(args.output_dir):
        print(path)
    return 0


if __name__ == "__main__":
    sys.exit(main())
