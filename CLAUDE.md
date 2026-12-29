# CLAUDE.md

Follow [AGENTS.md](AGENTS.md). That file is the ruleset for every coding agent. The root [README.md](README.md) is the hardware description. This file only keeps notes that are easy to miss while editing and that AGENTS.md does not already spell out.

## Spin geometry: leash poi, do not assume hub rotation

The rotation center is the performer's hand, not LED 0 and not the middle of the strip. The strip is offset from that center (default 60 cm to the middle) and sweeps an arc. Columns advance at `degreesPerColumn` (auto: LED pitch over that radius, 0.66 degrees at 60 cm with 144 LEDs/m) and the bitmap tiles when the column index wraps. Do not stretch one image to 360 degrees, do not polar-map the picture around a hub LED, and do not compensate inner and outer LEDs with different radii. The full rule is in [AGENTS.md](AGENTS.md). Change it only if the owner asks.

## Paired storage: user files match on every paired poi

Images, banks, saved patterns, and sequences on the SD card must match on every paired poi, in mirror mode and in independent mode. A change on one poi is copied under the same filename or stem. Hardware settings stay local. The full rule is in [AGENTS.md](AGENTS.md). Change it only if the owner asks.

## While editing firmware

- LED loops use the runtime range `g_displayLedStart` and `g_displayLeds`. `NUM_LEDS` stays 32. `DEFAULT_SACRIFICIAL_LEDS` is 0.
- The Teensy display loop stays non-blocking.
- Image columns run along the strip: the LED at `g_displayLedStart` is the bottom of the image. See [docs/POV_DISPLAY_ORIENTATION_GUIDE.md](docs/POV_DISPLAY_ORIENTATION_GUIDE.md).
- Names: `camelCase` for functions and locals, `PascalCase` for types, `UPPER_CASE` for constants.
- The SD card is on the Teensy. The ESP32 reaches it only over the UART in [AGENTS.md](AGENTS.md). Do not add an SPI SD driver on the ESP32.

## Project memory

Bug logs and decision records live in `docs/project_notes/`. The procedure for updating them is [.claude/skillz/SKILL.md](.claude/skillz/SKILL.md). When a note disagrees with [AGENTS.md](AGENTS.md) or [README.md](README.md), those two win. Update the note. Do not paste a second copy of the agent rules into this file.
