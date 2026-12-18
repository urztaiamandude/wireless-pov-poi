---
name: esp32-webapp
description: Use when editing the React UI the ESP32 serves from SPIFFS, the PROGMEM fallback page, REST calls from that UI, display limits, or the local Vite preview.
---

# ESP32 web UI

[AGENTS.md](../../../AGENTS.md) is the ruleset. If this skill disagrees with it, follow AGENTS.md and fix this skill.

Use `esp32-firmware` for routes implemented in `esp32_firmware.ino`. Use `phone-apps` for the Capacitor shell. The phone app is this same React code.

## Where to work

The app is `firmware/esp32_firmware/webui/` (React 19, Vite 6, TypeScript). Shared bounds live in `displayLimits.ts`. `MAX_BRIGHTNESS` there is 199 and must match `firmware/teensy_firmware/LedPower.h`.

The device serves `webui/dist` from SPIFFS (`data_dir` in the ESP32 `platformio.ini`). When SPIFFS has no `/index.html`, the sketch serves the PROGMEM `rootPage` in `esp32_firmware.ino`. On-device behavior is fixed in this React app or in that sketch. `web_preview.html` and `test_webui_server.js` are local tools.

## UI hold

Do not build out this UI until all three are true:

1. Every adjustable function has a control.
2. The pairing and dual-control design is settled.
3. Sound-reactive support exists (gain and sensitivity, not only pattern ids that read the mic).

Until then, do not add pages or controls, and do not upload a rebuilt bundle (`pio run -t uploadfs`). A missing control is a UI prerequisite: add the setting or endpoint in firmware when the task asked for the setting, and leave the control for the full UI. The gap list is `docs/AUDIT_settings_pairing_sound.md`. The same hold is stated in `docs/POV_REFERENCE_GAP_ANALYSIS.md`.

A fix to a control that already ships is allowed. Typecheck and build that fix. Still do not upload it unless the owner asked to put that fix on a device.

The React app does not call `/api/multipoi/*`. Pairing controls live on the PROGMEM page today. Do not add a fleet or dual-control screen to React to close that gap while the hold is in effect.

## Guardrails

- Brightness sent to `POST /api/brightness` goes through `clampBrightness`. The ceiling is 199.
- Image rows in the browser are top-first. `POST /api/image` flips them so LED 0 is the bottom of the picture. Height follows the LED count, 1–32. Width stays at most 400. Do not polar-map or stretch a bitmap across 360 degrees.
- Pattern ids are 0–18. Retro strobe is 18, and its speed byte keeps bit 7 as the RGB flag (`RETRO_STROBE_SPEED_MAX` is 127).
- The PROGMEM page stays self-contained: no CDN, relative `/api` paths. The React app may use npm. `check_forbidden_patterns.py` runs before the ESP32 PlatformIO build and rejects CDN URLs, `<script type="module">`, and bare ES imports in `webui/dist`. Do not add a CDN link to a file that is copied into that bundle.
- Vite dev server: port 3000, host `0.0.0.0`, proxy `/api` to `VITE_API_PROXY_TARGET` (default `http://192.168.4.1`). In the browser and under Vite, API calls stay relative. The phone uses `deviceAddress.ts` instead.
- Name the original creator in a comment wherever you adapt code or only an idea, and add the same credit in `CREDITS.md`. Do not copy Open-Pixel-Poi (GPLv3), WLED (EUPL), or SmartPoi (no license).
- This tree is under `firmware/`, so the change goes through a pull request. Do not commit it on `main`. Docs-only and hardware-only edits can go to `main`, in their own change, not mixed with this app.

## Verify

```bash
cd firmware/esp32_firmware/webui && npx tsc --noEmit
cd firmware/esp32_firmware/webui && npm run build
```

`npx tsc --noEmit` is the check. There is no ESLint config. A green `npm run build` is not an uploadable SPIFFS image: current Vite output is `<script type="module">` plus split chunks, and `python3 check_forbidden_patterns.py` from the repo root fails that `dist/` (ES-module rules). Leave the bundle that way while the UI hold is in effect. Do not reconfigure Vite into a classic single script unless the owner asked to ship the page.

Without hardware, `npm run dev` still renders. API calls fail until a poi or a proxy target answers. The mock server is `node firmware/esp32_firmware/test_webui_server.js` on port 8765.
