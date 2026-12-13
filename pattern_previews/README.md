# Pattern Previews

Static renders of all 18 firmware LED patterns.
Each image shows the pattern animating over time (left to right).
Vertical axis = LED position on the strip. These checked-in previews are 31 LEDs tall. The generator default is now 32 (`NUM_LEDS`); run `python3 scripts/generate_pattern_previews.py` to refresh the files.

**Regenerate:** `python3 scripts/generate_pattern_previews.py`

## Basic Patterns (0-10)

| # | Pattern | Preview |
|---|---------|---------|
| 0 | Rainbow | ![Rainbow](00_rainbow.png) |
| 1 | Wave | ![Wave](01_wave.png) |
| 2 | Gradient | ![Gradient](02_gradient.png) |
| 3 | Sparkle | ![Sparkle](03_sparkle.png) |
| 4 | Fire | ![Fire](04_fire.png) |
| 5 | Comet | ![Comet](05_comet.png) |
| 6 | Breathing | ![Breathing](06_breathing.png) |
| 7 | Strobe | ![Strobe](07_strobe.png) |
| 8 | Meteor | ![Meteor](08_meteor.png) |
| 9 | Wipe | ![Wipe](09_wipe.png) |
| 10 | Plasma | ![Plasma](10_plasma.png) |

## Audio-Reactive Patterns (11-15)

These patterns respond to audio input. Previews use simulated audio.

| # | Pattern | Preview |
|---|---------|---------|
| 11 | VU Meter | ![VU Meter](11_vu_meter.png) |
| 12 | Pulse | ![Pulse](12_pulse.png) |
| 13 | Audio Rainbow | ![Audio Rainbow](13_audio_rainbow.png) |
| 14 | Center Burst | ![Center Burst](14_center_burst.png) |
| 15 | Audio Sparkle | ![Audio Sparkle](15_audio_sparkle.png) |

## Advanced Patterns (16-17)

| # | Pattern | Preview |
|---|---------|---------|
| 16 | Split Spin | ![Split Spin](16_split_spin.png) |
| 17 | Theater Chase | ![Theater Chase](17_theater_chase.png) |
