# Credits

This repository is MIT licensed. See [LICENSE](LICENSE).

[docs/POV_REFERENCE_GAP_ANALYSIS.md](docs/POV_REFERENCE_GAP_ANALYSIS.md) compares this project with the works below. Names and licenses are taken from those repositories' license files, SPDX headers, READMEs, and GitHub profile names. Where a repository lists no author, the GitHub owner is named. No source from a GPL or EUPL project is copied into this tree. SmartPoi publishes no license, so nothing from it is copied either.

The sync change that saves pairing and rebroadcasts the show uses two of those ideas: Supernova's repeated full-state broadcast, and SmartPoi's single publisher. The code in `firmware/esp32_firmware/src/sync_logic.h` and `espnow_sync.h` says so at the top.

The Banks playlist UI and starter Bank A work in `firmware/esp32_firmware/webui/components/Banks.tsx`, `firmware/teensy_firmware/BankPlaylist.h`, `firmware/esp32_firmware/webui/starterBank.ts`, and `scripts/generate_starter_bank.py` draws inspiration from WLED, Open Pixel Poi, and SmartPoi. Those files name the authors. No source from those projects is copied.

Roaring Fire in `firmware/esp32_firmware/webui/roaringFire.ts` reproduces NumPy's `default_rng` stream (SeedSequence and PCG64) so the Banks UI matches `scripts/generate_starter_bank.py`. NumPy is BSD-3-Clause, NumPy Developers. https://github.com/numpy/numpy

The other projects are listed because the gap analysis draws on them. The sync change does not take code or behavior from them.

## Adafruit Supernova POV Pixel Poi V2

- Guide: https://learn.adafruit.com/supernova-pov-pixel-poi-v2
- Code: https://github.com/adafruit/Adafruit_Learning_System_Guides (`Supernova_POV_Poi_V2`, commit `988cbb9`)
- Author: Erin St Blaine for Adafruit Industries (SPDX header on `poi/code.py` and `controller/code.py`, 2026)
- License: MIT. The repository LICENSE is Copyright (c) 2018 Adafruit Industries. The Supernova files add their own MIT SPDX header.

The gap analysis uses the guide and that code for a broadcast controller, folder image libraries, a boot listen window, a battery bar, and a late-loop catch-up. The sync firmware uses one idea from the controller: the whole show is sent again about once a second so a poi that missed a packet or rebooted can catch up. The packet format, radio, and CircuitPython are not used. Nothing is copied.

## SmartPoi ESP32

- https://github.com/tomjuggler/SmartPoi_ESP32 (commit `a264956` was the one the gap analysis read)
- Author: GitHub owner `tomjuggler`, profile name Tom. The README points at https://www.circusscientist.com/ and Magic Poi. It does not give a legal name beyond that.
- License: none. The repository has no LICENSE file.

The gap analysis uses it for ESP-NOW main/auxiliary state, a button, UDP pixels, and OTA. The sync firmware uses one idea: one poi publishes the show and the other applies it. Here the publisher is the lowest MAC, not a stored main/aux flag. The Banks quick-access tiles (every generated mode 0–19, grouped, plus Blackout), the grouped generated picker families, and bank playlists are inspired by SmartPoi's pattern families and special slots. Pattern 19 One LED is original to this project (single-LED rave poi / chemical-light nostalgia); no source was adapted for it. No SmartPoi source is copied.

## SmartPoiOffline

- https://github.com/tomjuggler/SmartPoiOffline (commit `068e446`)
- Author: the sketch credits Tom Hastings (www.bigtop.co.za). The GitHub owner is `tomjuggler`.
- License: none. The repository is a README and one sketch, with no LICENSE file.

The gap analysis notes the packed R3G3B2 pixel as a reference and does not recommend it for this project. This sync change does not use it. No source is copied.

## Open-Pixel-Poi

- https://github.com/Mitchlol/Open-Pixel-Poi (the gap analysis also looked at the fork `urztaiamandude/Open-Pixel-Poi` at `719c733`)
- Author: GitHub owner `Mitchlol`, profile name Mitch Lustig. The README does not add another name.
- License: GNU GPL-3.0 (repository LICENSE and the README).

The gap analysis uses it for the button menu, battery UX, timed sequencer, BLE app, and current limiting. Those are not in this sync change. Starter Bank A and bank entries treat each pattern as an image or generated reference the performer picks into a saved bank, which builds on the Open Pixel Poi patterns-are-images and banks idea. No GPL source is copied.

The BLE bridge reuses the Open-Pixel-Poi opcode numbers, including `CC_SET_PATTERN` (`0x04`) and `CC_SET_PATTERN_ALL` (`0x06`). Auto-cycle on `0x06` is that project's "play every stored pattern" idea, applied to this firmware's 19 pattern slots. Open-Pixel-Poi `CC_SET_PATTERN` uploads a bitmap; this poi's `0x04` body is the type-and-color pattern record in [docs/BLE_PROTOCOL.md](docs/BLE_PROTOCOL.md). No GPL source is copied.

## pov-library

- https://github.com/shurik179/pov-library (the gap analysis also looked at the fork `urztaiamandude/pov-library` at `d95651e`)
- Author: LICENSE line "Copyright (c) 2022 shurik179". The README does not name a person. The same GitHub account's povstaff README names Alexander Kirillov as the author of that other project.
- License: MIT.

The gap analysis uses it for BMP loading, `imagelist.txt`, and USB upload. Copies of `BMPImageReader.h` and `BMPImageSequence.h` were already in this repo and are still not wired in. This sync change does not use them and does not copy new code from pov-library.

## povstaff

- https://github.com/shurik179/povstaff (v4.1, commit `83ab6f1`)
- Author: Alexander Kirillov, named in the README and in "Copyright (c) 2020 Alexander Kirillov". The README says the staff is based on earlier Adafruit work by Phillip Burgess and Erin St Blaine.
- License: MIT.
- Write-up: https://www.instructables.com/Persistence-of-Vision-LED-Staff/ and https://povstaff.readthedocs.io

The gap analysis uses it for angle-integrated columns, rest and spin gestures, and the battery bar. This sync change does not take that behavior. No source is copied.

## WLED

- https://github.com/wled/WLED (the gap analysis read upstream commit `7f22045b`; the README now points at https://github.com/wled-dev/WLED)
- Author: Christian Schwinne (GitHub `Aircoookie`) and individual WLED contributors. The LICENSE says "Copyright (c) 2016-present Christian Schwinne and individual WLED contributors". The README says it was originally created by Aircoookie and is now maintained by a community under the Open Home Foundation.
- License: European Union Public Licence v1.2 or later (EUPL-1.2).

The gap analysis uses it for audio analysis, presets, deep sleep, the battery usermod, and the POV Image effect. This sync change does not use those. The Banks web shell is inspired by WLED's preset/playlist-style pattern-picker UI. No EUPL source is copied.

## FastLED

- https://github.com/FastLED/FastLED
- Author: Daniel Garcia, named in `library.properties` (`Daniel Garcia`). The SK9822 build selects his `SK9822Controller` template. No FastLED source is copied into this tree.
- The 12 MHz SK9822 default, and the 6 MHz APA102 default this repo already follows, are the FastLED 3.7.6 clock change. The release notes around that version are from the period Zach Vorhies (GitHub `zackees`) was maintaining FastLED.
- License: MIT. The repository LICENSE is the MIT license, copyright Daniel Garcia and contributors.

`firmware/teensy_firmware/LedChipset.h` names the controller and the clock. The APA102 `addLeds` call still omits an explicit rate. The SK9822 call passes 12 MHz so a later library default cannot move it.

## Mark Kriegsman / FastLED Fire2012

- Example: Fire2012 in FastLED, https://github.com/FastLED/FastLED
- Author: Mark Kriegsman. FastLED itself is maintained as Daniel Garcia's library (see FastLED above).
- License: MIT, same as FastLED.

Pattern 4 is adapted from that Fire2012 heat simulation: cool each cell, drift heat along the strip, and spark at the base. `firmware/teensy_firmware/FireSim.h` names Kriegsman. Gyro and MAX9814 modulation, the 16 ms step gate, and the handle-to-tip orientation are this project's. No FastLED source is copied.

## Paul Stoffregen

- https://www.pjrc.com/why-apa102-leds-have-trouble-at-24-mhz/
- Author: Paul Stoffregen, PJRC.

FastLED's 3.7.6 clock note cites that page for why an APA102 strip should not be clocked at 24 MHz by default. This firmware does not copy the article. The SK9822 build stays at 12 MHz, the rate FastLED chose after that note, instead of the older 24 MHz SK9822 default.

## Vite classic-script HTML rewrite

- Vite HTML plugin: https://github.com/vitejs/vite (`packages/vite/src/node/plugins/html.ts`). Vite always writes `<script type="module" crossorigin>` for a production app build.
- Rewrite idea: https://github.com/vitejs/vite/discussions/11926 (answer by chenxch) and https://stackoverflow.com/questions/73017974 (answer by rakeen). Those answers strip `type="module"` and `crossorigin` so the built file loads as a classic script.

`firmware/esp32_firmware/webui/vite.config.ts` uses that rewrite, and keeps `defer` because a module script already waits for the document. The plugin is original to this repo. No Vite, discussion, or Stack Overflow source is copied.
