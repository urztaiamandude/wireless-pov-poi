# Settings, pairing / dual-control, and sound-reactive audit

**Audit as of Dec 12, 2026.** Repository `urztaiamandude/wireless-pov-poi`, `main` at commit `7c79096`.

This audit was done by reading the source only. Nothing was built, flashed or run on hardware, so statements about runtime behaviour are inferences from the code.

**Web UI rebuild on hold.** The full React web UI (`firmware/esp32_firmware/webui`) should not be built or uploaded until every adjustable function has a control in the UI. That is the coverage this audit maps in Part 1, along with the pairing and dual-control design in Part 2.

**Separate firmware PR.** The 0xFE framing bug and the image-height bounds bug (Part 3, items 1 and 2) are being fixed in a separate firmware pull request. They are recorded here for completeness.

File abbreviations used below:

| Short name | Path |
|---|---|
| `tz` | `firmware/teensy_firmware/teensy_firmware.ino` |
| `esp` | `firmware/esp32_firmware/esp32_firmware.ino` |
| `en` | `firmware/esp32_firmware/src/espnow_sync.h` |
| `ble` | `firmware/esp32_firmware/src/ble_bridge.cpp` |
| `ui/` | `firmware/esp32_firmware/webui/` |

Line numbers marked "~" are approximate.

---

## Part 1: Settings coverage

Scope: every runtime-adjustable parameter or function in both firmwares, checked against the React web UI, the built-in `rootPage` (PROGMEM in `esp`), and the native app.

The "native app" is the Capacitor wrapper around the same React code, so it has no extra controls. `ble_bridge.h` mentions a Flutter app, but no Flutter app is in the repo.

### 1.1 Gap table

| Parameter (where defined) | Range / default | Persists across reboot? | React UI | rootPage | Gaps and mismatches |
|---|---|---|---|---|---|
| Mode and index (Teensy cmd 0x01, `tz` ~1050; `esp` `handleSetMode` 2564) | mode 0–4 (idle, image, pattern, sequence, live); default mode 0 | No | ✅ | ✅ | `/api/status` `count` is wrong (Part 3, item 7). The ESP32 does not validate mode or index. |
| Brightness (0x06; `esp` `handleSetBrightness` 2597) | 0–199, default 128 | No | ✅ | ✅ | None. The 199 cap agrees across Teensy `LedPower.h`, ESP32 and `ui/displayLimits.ts`. |
| Frame rate (0x07; `esp` `handleSetFrameRate` 2623) | UI range 10–1000 fps; boot default 50 fps (Teensy `frameDelay` = 20 ms, `tz` ~198) | No | ✅ Dashboard:1535, AdvancedSettings:553 | ✅ (10–1000) | The ESP32 does not clamp the value. AdvancedSettings starts its slider at a hardcoded 60 and never reads the device. The Dashboard also assumes 60 until `/api/status` answers. |
| ESP32 power mode (`esp` `handlePowerMode` 2652) | performance / balanced / powersave / ultrasave; default balanced | No | ✅ | ✅ | Not relayed to the peer. Switching back to a higher mode does not restore brightness or frame rate. "performance" sets 1000 fps. |
| Pattern slot: type, colour 1, colour 2, speed (0x03; `esp` `handleUploadPattern` 2714) | 19 slots (types 0–18); speed 1–255 | Yes, saved to SD `/poi_patterns/default.pat` and restored at boot if an SD card is present (`tz` 1408, ~2292) | ✅ all 19 | ⚠️ no Retro Strobe (18) button | For pattern 18 the speed byte is split: bit 7 is the RGB flag, bits 0–6 are the timing. Dashboard clamps to 127, and `RetroStrobe.tsx` has an RGB toggle. `/api/sync/data` omits pattern 18. `ui/types.ts:36` says pattern ids are 0–17. |
| Sequence (0x04; `esp` `handleUploadSequence` 2779) | slots 1–4 (slot 0 is the demo); up to 10 items; 100–65535 ms per item | No (RAM only) | ✅ ImageLab | ✅ | The Teensy does not validate `count` (`tz` 1419). A BLE client could send more than 10, and `displaySequence` would then index past `items[10]`. |
| Image upload (0x0B slot + 0x02; `esp` `handleUploadImage` 2893) | width ≤ 400; height ≤ 64 on the ESP32 (`esp` 159), ≤ 32 in the React UI; upload slots 5–127 | Auto-saved to SD as `upNNNNN.pov` and autoloaded into slots 5+ at boot | ✅ | ✅ (width max 100, height fixed at 32) | Bugs in Part 3, items 1, 2 and 5. rootPage width max 100 vs 400 elsewhere. |
| Live frame (0x05; `esp` `handleLiveFrame` 3067) | up to 32 LEDs | No | ✅ `LiveDraw` | ✅ | Uses the ESP32's own LED count, which can disagree with the Teensy's. |
| LED count / sacrificial LEDs (0x09 set, 0x0A get; `esp` `handleGetLEDConfig` 4518 / `handleSetLEDConfig` 4530; `tz` 258–290) | count 2–32, sacrificial 0 to count−1; default 32 / 0 | Yes, in two places: ESP32 Preferences and Teensy EEPROM 0–2 | ✅ AdvancedSettings | ❌ | Two sources of truth. The ESP32 never asks the Teensy (0x0A) for its value, never pushes its stored value at boot, and does not wait for an ack. |
| Battery limits (0x12 get / 0x13 set; `esp` `handleGetBatteryConfig` 2336 / `handleSetBatteryConfig` 2363; `tz` 375–412) | warn 10.5 V, critical 9.6 V, cutoff 9.0 V (allowed 6.01–12.6 V, must be strictly cutoff < critical < warn); capacity 1300 mAh (100–20000); cutoff enabled = true | Yes, Teensy EEPROM 16–26 | ✅ Dashboard:1072–1088 | ✅ | Ranges match everywhere. Compile-time only, with no UI: hysteresis 0.15 V and cutoff debounce 3000 ms (`BatteryMonitor.h:109–113`), low/critical brightness caps 80 and 32 (`tz` ~85–86), the critical blink timing, and the INA219 shunt 0.1 Ω and calibration 4096 (`BatteryMonitor.h:100–102`). The shunt is duplicated by hand as `kBatteryShuntOhms` in `esp` ~131. The pending INA219 shunt marking therefore means rebuilding both firmwares, unless it becomes runtime-settable. |
| Spin / column timing (0x15 get / 0x16 set; `esp` `handleGetSpinConfig` 2486 / `handleSetSpinConfig` 2515; `tz` 434–460) | radius 10–150 cm (default 60); 0.2–10 degrees per column (auto = 0.66 at 60 cm); minimum rate 30–1500 deg/s (default 180); sync enabled = true; auto pitch = true | Yes, Teensy EEPROM 32–40 | ✅ | ✅ | Ranges match. The axis is read-only by design. Gyro filter constants are compile-time. |
| Self-test (0x17; `esp` `handleGetSelfTest` 3244 / `handleRunSelfTest` 3248) | – | – | ✅ | ✅ | `POST /api/selftest` blocks the single-threaded server for up to 8 s. |
| SD images (0x21 list, 0x22 delete, 0x24 load; `esp` 3286–3445) | – | SD | ✅ | ✅ | `/api/sd/info` always reports 0 for the sizes, and its comment claims no SD info command exists, but Teensy 0x23 does exist (`tz` 1269). No endpoint exposes 0x20 (save an image by name). |
| SD pattern presets (0x30; `esp` 3455–3566) | names `[A-Za-z0-9_-]` | SD | ✅ | ❌ | No endpoint for preset delete (Teensy 0x30 sub-command 0x04). |
| WiFi STA (router) credentials (`esp` 4393–4515) | – | Yes, Preferences | ✅ AdvancedSettings | ✅ | The AP SSID and password are hardcoded (`esp` 111–112: `POV-POI-WiFi` / `povpoi123`). There is no UI for them, no AP channel setting, and the SSID is identical on both poi. |
| Device name, sync group, auto-sync (`esp` `handleDeviceConfig` 4343 / `handleDeviceConfigUpdate` 4356) | – | Yes, Preferences | ❌ | ✅ | A rename does not reach the ESP-NOW local name (`setLocalName` is never called), the mDNS TXT record, or the BLE name. `syncGroup`, `autoSync` and `syncInterval` belong to the dead legacy HTTP sync; `syncInterval` has no setter. |
| Multi-poi: pair, unpair, mirror / independent, per-peer commands (`esp` 3854–4025) | – | No (peers held in RAM) | ❌ | ✅ | **The React app never calls `/api/multipoi/*`.** `autoPair` has no setter or endpoint. |
| BLE Nordic UART service (`ble`) | – | – | ❌ | ❌ | See Part 3, item 9. |
| Strip colour order (`COLOR_ORDER BGR`, `tz` ~57–58) | BGR / BRG | Compile-time | ❌ | ❌ | The header says "verify on first power-up; many strips are BRG". It is compile-time only, so a runtime option is a gap. |
| Audio patterns 11–15 (`tz` 1667–1880) | – | – | selectable as patterns; no gain/sensitivity control | selectable; no gain control | No sensitivity or noise-floor adjustment exists. See Part 4. |

### 1.2 Other audit results

- **UI controls that call nonexistent endpoints:** none. Every API path used by `ui/` and by `rootPage` is registered in `setupWebServer` (`esp` 404–463).
- **Mismatches:**
  - `ui/components/Dashboard.tsx:942` posts `{action, val}` to `/api/sync/execute`. That handler needs `peerId` (`esp` 4243), so it returns 400, and the UI swallows the error.
  - The rootPage image width maximum is 100 (`esp` 851), while React and the firmware allow 400.
  - The rootPage `content-index` maximum is 17 (`esp` 748).
  - The Dashboard "Synchronized" toggle is client-side only. Every command targets the connected poi, and `DEFAULT_DEVICES` holds a single hardcoded `POV_LEADER` entry (`Dashboard.tsx:40`).
- **Not checked line by line:** request-body shapes of every rootPage JavaScript call, PatternPreview and ImageLab.

---

## Part 2: Pairing and dual control

### 2.1 Current design

The pairing, persistence, and clock paragraphs below describe the firmware before ADR-022. Current behavior is [POI_PAIRING.md](POI_PAIRING.md): peers are saved, a new peer needs a 30 s window on both poi, and only the lowest MAC sends the clock and the show heartbeat.

**Identity**
- The device ID is the MAC address.
- The default name is "POV Poi XX:XX" (`esp` 4033).
- The mDNS hostname is `povpoi-<last 6 of ID>` (`esp` ~269).
- The BLE name is the constant "Wireless POV Poi" (`ble_bridge.h`). Both poi advertise the same BLE name.

**Network roles**
- Both poi run WiFi in AP+STA mode (`esp` `setupWiFi` ~375–392).
- They use the same SSID and password and the same AP address, 192.168.4.1.
- There is no leader or follower role.

**Pairing (ESP-NOW)**
- The rootPage "Pair" button calls `POST /api/multipoi/pair`, which calls `startPairing()`. That broadcasts `MSG_PAIR_REQUEST` (`en` ~204).
- Any poi in range auto-accepts, because `_autoPairEnabled` defaults to true. It registers the sender as a peer and replies with `MSG_PAIR_RESPONSE` (`en` `handlePairRequest` ~548). There is no confirmation or code.
- Peers live in RAM only, so pairing is lost on every power-up.
- Heartbeats are broadcast every 2 s, and a peer is marked offline after 10 s (`en` ~188, `checkPeerTimeouts`).

**What reaches the second poi today**
- In mirror mode, only mode, pattern, brightness and frame rate changes are broadcast (`esp` 2590, 2614, 2644, 2679, 2765).
- Independent mode adds `/api/multipoi/peercmd`, which supports the same four commands (`esp` 3959).
- **Not relayed:** images, sequences, live frames, power mode, spin settings, battery limits, LED config, SD operations, self-test, and device or WiFi config.
- A mirrored "image mode" sends a slot number, but the peer's slot holds different content or nothing.
- The rootPage has peer controls. The React app has none.

**Time sync is broken**
- Both poi broadcast `MSG_SYNC_TIME` every 5 s while paired in mirror mode (`en` 196, 434).
- Each receiver computes `offset = peer clock − local clock` (`en` 704) and forwards it to its Teensy (`esp` `applySyncTimeToTeensy` 3841, `tz` 1121 and 1504).
- Each poi therefore adopts the other's clock, and the skew keeps its size with the sign flipped. The two never converge.
- The offset is never cleared on unpair.

**Status of the other poi**
- Only mode, index and brightness are known (`/api/multipoi/status`).
- There is no peer battery, frame rate or SD state.

**Legacy HTTP/mDNS sync**
- `esp` 4081–4340.
- It is a stub: `handleSyncPush` acknowledges the data and ignores it.
- mDNS discovery only works when both poi share a LAN through STA.

### 2.2 Proposed design: one web app controls both poi

The phone talks HTTP to whichever poi it joined. Call that poi the **gateway**. The gateway reaches the other poi over ESP-NOW.

1. **Target selector.**
   - Every control POST accepts `"target": "self" | "peer" | "both"` (default: current behaviour).
   - `sendTeensyCommand` (`esp` 3676) is the single place where frames are sent to the UART.
   - A target context lets it either write locally, tunnel the same bytes to the peer, or do both.
2. **Relay tunnel.**
   - Add `MSG_RELAY_REQ` / `MSG_RELAY_RSP` messages to `en`. The unused `MSG_PEER_CMD` (0x40) slot is free.
   - Each message carries a request id plus a Teensy frame of at most about 230 bytes.
   - The peer writes the frame to its UART and returns the ack or reply bytes.
   - Move ESP-NOW receive handling out of the WiFi task callback into a queue that `loop()` drains. Today `applyModeToTeensy` and its siblings write Serial2 from the callback (`esp` 3773+).
   - This covers every small command with one change.
3. **Image relay.**
   - Split `handleUploadImage` (`esp` 2893–3060) so that forwarding to the Teensy becomes `forwardImageToTeensy(buf, w, h, slot)`.
   - Stream the image to the peer in chunks of about 230 bytes, with sequence numbers and windowed acks. The largest image takes roughly 335 frames.
   - The gateway chooses the slot and tells the peer, so both poi store the image in the same slot.
   - The peer's UART still needs about 6.7 s at 115200 baud for a maximum-size image.
4. **Pairing and identity.**
   - Persist peers (MAC, name, side) in Preferences and re-register them at boot.
   - Make pairing an explicit 30 s window, then call `setAutoPair(false)`.
   - Add a Left / Right label for each poi.
   - Give each poi a unique AP SSID such as `POV-POI-<mac4>`.
   - Pin the AP channel with `softAP(ssid, pw, channel)`. Joining a router through STA can drag the AP onto the router's channel, which breaks ESP-NOW between a poi on the router and one that is not. Preferably, leave STA off while paired.
5. **Clock sync.**
   - The poi with the lower MAC is the time leader, and only the leader sends time sync.
   - The follower measures round-trip time over 3 ping/pong samples.
   - It applies `offset = leader − local + RTT/2`, and clears the offset on unpair or in independent mode.
   - Touches `en` `loop()` and `handleSyncTime`, and `esp` 3841.
6. **Status of both poi.**
   - Add battery percent, battery flags, frame rate and SD state to `HeartbeatPayload`.
   - The gateway already polls its own Teensy every 5 s in `checkTeensyConnection`.
   - Expose one `GET /api/fleet` so the UI does not need three polls every 2 s per device.
7. **React app changes.**
   - Add `fleet.ts` and an API wrapper that carries `target`.
   - Replace `DEFAULT_DEVICES` and every `isSyncMode ? [devices[0]] : [activeDevice]` site in `Dashboard.tsx` (about 15).
   - Remove the broken `Dashboard.tsx:942` call.
   - Port the rootPage Sync tab (`esp` ~1756–1830) into a new view with per-poi battery tiles.
8. **Only one poi powered on.**
   - The gateway marks the peer offline within 10 s.
   - Mirror broadcasts are skipped, as they already are when no peer is online.
   - Peer-targeted requests should fail fast with a "peer offline" error, while "both" falls back to self.
   - When a peer comes back (`handleHeartbeat`, `wasOffline` branch in `en`), push the current mode, pattern, brightness and frame rate to it.
   - Images are not replayed automatically; the UI should offer "resend images".
   - If the phone joins the other poi instead, the roles simply swap.

---

## Part 3: Bugs, dead code and risky defaults

### High

1. **Frames end at the first 0xFE byte.** *Being fixed in a separate firmware PR.*
   - The Teensy ends any command frame at the first 0xFE byte (`tz` `processSerialCommands` 997–1040, check at 1032).
   - Only commands 0x16 and 0x17 are length-framed.
   - Raw RGB image data, live frames and pattern colours routinely contain the value 254, so such an image is truncated and the remaining bytes are parsed as junk.
   - Nothing escapes or clamps the payload (`ui/povImage.ts`, `esp` ~3030).
   - Fix: length-frame 0x02, 0x03 and 0x05, or clamp payload bytes to 253.
2. **Out-of-bounds image height.** *Being fixed in a separate firmware PR.*
   - `pixels` is `[IMAGE_MAX_WIDTH][IMAGE_HEIGHT]` = `[400][32]`.
   - But the Teensy accepts heights up to `IMAGE_HEIGHT * 2` = 64 (`tz` 1327 and 1370–1381), and the ESP32 allows 64 (`esp` 159).
   - Heights above 32 write into neighbouring columns.
   - The React UI caps height at 32, but API and BLE clients are not protected.
3. **Time sync diverges.** See Part 2.1 (`en` 196, 434, 704).
4. **ESP-NOW callbacks write the UART from the WiFi task.** This races the HTTP handlers (`esp` 3728–3852).

### Medium

5. **Upload-slot collision.** `state.nextImageSlot` restarts at 5 on every boot (`esp` 304 and 2985), while the Teensy autoloads SD images into slots 5 and up. After a reboot, new uploads overwrite those loaded images.
6. **SD clutter.** Each upload auto-saves a new SD file (`upNNNNN.pov`) with no cleanup, against a `MAX_SD_FILES` limit of 100.
7. **Wrong image count.** `/api/status` returns `count = imageCount > 0 ? imageCount : 10` (`esp` 2249). After one upload the UI limits content navigation to index 0, even though the upload went to slot 5.
8. **Pattern save cost.**
   - Every pattern upload rewrites `default.pat` on SD synchronously, which blocks the display loop (`tz` 1408 and `savePatternPreset` 2572).
   - It opens the file with `FILE_WRITE` (`tz` 2588).
   - If that mode appends in the Teensy SD library, as is likely, the file would grow and the loader would read stale patterns. **Not confirmed.**
9. **BLE issues** (`ble`):
   - Both poi advertise the same name.
   - There is no pairing or authentication.
   - Unknown opcodes pass straight through to the Teensy, including battery limits, LED config, self-test and SD delete. BLE also bypasses ESP32 `state` and the mirror broadcast.
   - `CC_SET_PATTERN_ALL` sends mode 2, index 255, which the Teensy treats as invalid and blanks the LEDs.
   - Responses lose their first payload byte, because the bridge assumes a length byte that Teensy replies do not have. An ack loses its command code.
10. **Open API.** There is no authentication, CORS is open to all origins (`esp` 470), and the AP password is fixed in source (`esp` 111–112).
11. **Blocking handlers.** The server is the synchronous `WebServer`. Self-test blocks up to 8 s, and battery or spin polls block up to 300–400 ms each. Polling would double with two poi, and stalls delay everything, including heartbeats.

### Low / dead code

- The legacy HTTP sync (`esp` 4081–4340) and `syncGroup` do nothing.
- `MSG_PEER_CMD` and `PeerCmdPayload` are unused in `en`.
- `cachedFrameDelay` is a uint8 that overflows below 4 fps, and it is otherwise unused.
- Teensy command 0x0A (get LED config) is never called by the ESP32.
- The `/api/sd/info` comment (`esp` 3331) is wrong, because Teensy 0x23 exists.
- Sequences are not persisted.

### Risky defaults

- **Missing INA219:** it only prints a serial message (`tz` ~641). The pack then has no low-voltage protection, and the UI shows nothing alarming.
- **Performance mode:** it sets 1000 fps.
- **Auto-pair:** pairing auto-accepts from any device in range (`en`).

---

## Part 4: Sound-reactive patterns

### 4.1 What the repo already has

- **Audio patterns 11–15** (`tz` 1667–1880): VU meter, pulse, audio rainbow, centre burst and sparkle.
  - They read a MAX9814 microphone on A0 (pin 14) with `analogRead`.
- **They sample far too slowly.**
  - `analogRead` is called once per `displayPattern()` call, which runs at the frame rate (about 50 Hz).
  - The "64-sample window" therefore spans about 1.3 s of aliased 50 Hz samples, and cannot track real audio as written.
  - These patterns ignore the mirror and sync mechanisms.
- **No analysis code:** there is no I2S, FFT or BPM code in either firmware. `docs/WIRING.md:346` lists an I2S MEMS mic as "requires code changes".
- **Web app:**
  - `ui/components/PatternPreview.tsx:572+` has a Web Audio mic analyser (`getUserMedia` + `AnalyserNode`, fftSize 256) that drives only the browser preview. Nothing is sent to the hardware.
  - `getUserMedia` fails when the page is served from `http://192.168.4.1`, which is not a secure context.
  - The Android manifest lacks `RECORD_AUDIO`.
  - The Capacitor app runs on `http://localhost` (`ui/capacitor.config.ts`), which is a secure context, so it can work there once the permission is added.
- The rootPage notes "Requires MAX9814 microphone on Teensy pin A0" (`esp` 807).

### 4.2 Free pins

- **Teensy 4.1:**
  - In use: pins 0, 1, 2, 11, 12 (reserved, SPI MISO next to the clock), 13, 14 (A0), 18, 19 and the SD pads.
  - Free: I2S bus 1 pins 21 (BCLK), 20 (LRCLK) and 8 (data in), plus 23 for an optional MCLK.
  - Confirm against the PJRC pinout.
- **ESP32-S3 N16R8:**
  - In use: the UART on GPIO 16 and 17.
  - Off limits: GPIO 35–37 (octal PSRAM), 26–32 (flash), 0/3/45/46 (strapping), 19/20 (USB) and 43/44 (console).
  - Free: GPIO 4, 5, 6, 7 and 15. Check which GPIO your devkit's onboard RGB LED uses.

### 4.3 Comparison

| | (a) I2S MEMS mic on the poi | (b) Phone analyses audio and sends it |
|---|---|---|
| Latency | Best, about 10–30 ms. A 1024-sample FFT at 44.1 kHz takes about 23 ms, and I2S DMA blocks about 3 ms. No radio hop if each poi has its own mic. | Phone mic about 60–120 ms (capture, WebView, analyser, radio). Local-file playback can be pre-analysed and scheduled ahead, which is effectively zero lag, but that needs the corrected clock sync from Part 2.2. |
| Sync between the two poi | A mic on each poi hears the same sound, so they stay locked acoustically (about 3 ms per metre of distance difference). Wind noise and position differ per poi. With a mic on only one poi, an ESP-NOW relay is needed anyway. | One ESP-NOW broadcast reaches both poi within about 1 ms of each other. Audio frames are idempotent, so a lost packet is harmless. |
| Wind noise | **Bad.** The design spin is 2 rev/s at a 60 cm radius, so the head moves at 12.6 rad/s × 0.6 m ≈ **7.5 m/s** through the air. Wind rumble at that speed sits in the bass region and swamps kick drums. A windscreen helps but does not fix it. Where the electronics sit relative to the radius could not be determined; a mic in the hand-side housing could do better. | None, because the phone is not spinning. |
| Battery | A MEMS mic draws about 1 mA (INMP441 about 1.4 mA, from memory), compared with the 3 A LED budget. The extra DSP load is small. | Nothing extra on the poi. The cost is on the phone (WiFi and screen). |
| Pins | Teensy 20, 21 and 8, or three ESP32 GPIOs. | None. |
| Firmware work | Teensy Audio library (`AudioInputI2S` → `AudioAnalyzeFFT1024`, or peak/RMS), or an ESP32 I2S task using the legacy `driver/i2s.h` (the project pins espressif32@6.9.0) plus esp-dsp. An ESP32 DSP task must run as its own FreeRTOS task, because `loop()` blocks for hundreds of ms. An ESP32 implementation also needs a new UART frame to the Teensy. | New Teensy command 0x18 carrying `{level, bass, mid, treble, beat, seq}`. Every value must stay ≤ 253, or the frame must be length-framed, because of the 0xFE bug (Part 3, item 1). Add `MSG_AUDIO` to ESP-NOW (broadcast). Add a fast ingest path on the ESP32 (see below). Rewire patterns 11–15 to read the remote level, falling back to a decay after about 300 ms without audio. |
| UI work | Source selector and gain slider. | New "Music" view: `<audio>` / file playback through `MediaElementSource`, or a mic fallback; an `AnalyserNode`; a spectral-flux beat detector; a latency-offset slider. Add `RECORD_AUDIO` for the mic path. |
| Main limits | Wind noise, and extra hardware on both poi. | A web page cannot capture another app's audio (Spotify, YouTube). Only audio the web app plays itself, or the phone mic, works. Native capture of other apps' audio on Android (`AudioPlaybackCapture`) needs a plugin, and apps can opt out. Whether Spotify allows it was not verified. |

**Transport for (b).** The existing synchronous `WebServer` is not suitable for a steady stream: a 30 Hz HTTP POST pays a TCP cost each time, and one battery or spin poll that blocks for 300–400 ms stalls the audio stream.
- Use a WebSocket (`WebSocketsServer` on port 81), or Web Bluetooth writes to the existing Nordic UART characteristic (write-without-response).
- Pause all polling while the Music view is active.
- The gateway applies each frame locally and broadcasts it once over ESP-NOW.

**BPM-grid scheduling** (events dated slightly in the future) needs the leader/follower clock fix. Start with event-driven beats, which need no clock sync.

### 4.4 Recommendation

**Go with (b) first: the phone does the analysis and broadcasts to both poi.**
- It needs no hardware, has no wind-noise problem, uses no pins and costs no poi battery.
- Both poi get the same event within about a millisecond through the one-broadcast relay that dual control needs anyway.
- For music played inside the web app, pre-analysing the track and scheduling beats ahead gives the "worked out digitally" timing.
- Use the phone mic as the fallback for music from other apps.

Alongside it:
- Fix patterns 11–15 to read the remote levels.
- Fix the 0xFE framing bug.

**Defer (a).** If standalone operation with no phone is wanted later, add an I2S MEMS mic on the Teensy (pins 8, 20, 21) with the Audio library's FFT. Mount it in a recessed, foam-covered port, and put one mic on each poi so they stay acoustically in sync.

---

## Could not determine

- Whether `FILE_WRITE` appends or truncates in the Teensy SD library.
- Whether Spotify permits Android `AudioPlaybackCapture`.
- Where the poi electronics sit relative to the spin radius (affects mic placement).
- The MEMS mic current draw and the Teensy I2S pin assignments are from memory; confirm against datasheets and the PJRC pinout.
- Which GPIOs the exact ESP32-S3 devkit uses for its onboard LED.
- Nothing was run, so the 0xFE truncation was read in the Teensy code but not reproduced.
- `docs/API.md` was not compared against the code.
