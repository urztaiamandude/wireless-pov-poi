# Starter Bank A

Thirteen starter image patterns for the Nebula Poi, each 180 columns ×
32 LEDs. The PNGs in this directory are generated from
[`scripts/generate_starter_bank.py`](../../scripts/generate_starter_bank.py)
and are not checked in; the formulas in that script are the source of
truth. The web UI Pattern Library
(`firmware/esp32_firmware/webui/starterBank.ts`) mirrors the same
formulas and renders the patterns procedurally in the browser, so
uploading from the Pattern Library and uploading a generated PNG give
the same picture.

The Pattern Library UI is inspired by WLED (Christian Schwinne /
Aircoookie and individual WLED contributors), Open Pixel Poi (Mitch
Lustig), and SmartPoi (Tom Hastings / GitHub `tomjuggler`). See
[`CREDITS.md`](../../CREDITS.md). No source from those projects is
copied.

## Slots

| Slot | Pattern | File |
|---|---|---|
| A1 | Nebula Spiral | `a01_nebula_spiral.png` |
| A2 | Aurora Curtain | `a02_aurora_curtain.png` |
| A3 | Checker Orbit | `a03_checker_orbit.png` |
| A4 | Fire Ring | `a04_fire_ring.png` |
| A5 | Split Spin | `a05_split_spin.png` |
| A6 | Starfield | `a06_starfield.png` |
| A7 | Waveform | `a07_waveform.png` |
| A8 | Rainbow Strobe | `a08_rainbow_strobe.png` |
| A9 | Mandala | `a09_mandala.png` |
| A10 | Ocean Swell | `a10_ocean_swell.png` |
| A11 | Sunset Bands | `a11_sunset_bands.png` |
| A12 | NEBULA Text | `a12_nebula_text.png` |
| A13 | Roaring Fire | `a13_roaring_fire.png` |

A1–A13 are bank labels for picking patterns, not device image slots.
Uploads are assigned a device slot by the ESP32 (web uploads start at
slot 5 and wrap after 127; see `docs/API.md`).

## Generate

```bash
python3 scripts/generate_starter_bank.py
```

That writes the 13 PNGs here. `--output-dir DIR` writes elsewhere, and
`--check` verifies the PNGs on disk match a fresh render without
writing anything. Requires Pillow. Roaring Fire also requires NumPy.

## Upload

Easiest: open the web UI Pattern Library, pick a pattern, and tap
**Upload to poi**. That renders the pattern in the browser and sends it
with `POST /api/image`; the poi shows it right away and the UI reports
the assigned slot.

Or upload a generated PNG through the Dashboard or Image Lab image
upload, the same as any other 180×32 image.

## Orientation

PNG row 0 (the top row) is LED 31, the top of the image along the
strip; the bottom row is LED 0. That matches `POST /api/image`, which
takes raw RGB top row first and flips once on the ESP32 so the top row
lands on LED 31. Do not flip the PNGs before uploading.

Roaring Fire uses that same orientation: `y = 0` is the outer flame
tip on LED 31, and `y = 1` is the handle base on LED 0. The 180
columns tile, so the flame continues across the wrap.

Columns wrap at 180, so a pattern tiles around the spin circle at the
fixed angular pitch (about 0.66° per column at the default 60 cm spin
radius) instead of stretching across 360°. One tile covers about
119° of the circle, so roughly three tiles show per revolution.
