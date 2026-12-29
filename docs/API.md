# HTTP API

The routes below are the ones `setupWebServer()` registers in `firmware/esp32_firmware/esp32_firmware.ino`. If this page and that function disagree, the sketch wins.

UART command bytes are in [PROTOCOLS.md](PROTOCOLS.md). This page does not redefine them.

## Base URL

On the access point `POV-POI-WiFi` (password `povpoi123`):

- `http://192.168.4.1`
- mDNS, when `MDNS.begin` succeeds: `http://povpoi-<id>.local`, where `<id>` is the last six characters of the device id with colons removed. There is no fixed `povpoi.local`.

The AP password is not an HTTP credential.

JSON bodies are read from the POST body (`server.arg("plain")`). No `/api/*` route reads query parameters.

## Authentication and CORS

There is no authentication. Any client that can reach the device can call every route.

`server.enableCORS(true)` is called before `server.begin()`. The sketch does not set an origin allow-list. On Arduino-ESP32 2.0.17 that helper adds `Access-Control-Allow-Origin: *`. CORS is open.

## Responses

Command handlers that talk to the Teensy wait for the UART ack (`0xAA`) or the matching framed reply before they answer **HTTP 200** with `"status": "ok"`. That means the Teensy accepted the frame. It does not mean an SD file changed, or that a peer received an ESP-NOW copy. A missing ack is **504** `{"error":"Teensy did not acknowledge the command"}`. A busy UART writer is **503**. `POST /api/live` is the exception: UART `0x05` has no ack, so that route returns after the write. `POST /api/sync/push` and `POST /api/sync/execute` are removed and return **404**.

Validation failures use **400**, **413**, **500**, or **503** and a body `{"error":"..."}`. They do not use `"status": "ok"`.

Two SD list routes use **HTTP 200** with an `error` string when the card is missing or the Teensy does not answer. See those routes below.

There is no rate limit and no WebSocket server. Nothing is registered at `/ws`. `GET /api/battery` is the pack reading.

## Display values the Teensy understands

`POST /api/mode` forwards `mode` and `index` with no range check. The Teensy display loop uses:

| `mode` | Meaning |
|---|---|
| 0 | Idle (LEDs off) |
| 1 | Image |
| 2 | Pattern |
| 3 | Sequence |
| 4 | Live frame |

Pattern ids are **0–19** (`MAX_PATTERNS` is 20):

| Id | Pattern |
|---|---|
| 0 | Rainbow |
| 1 | Wave |
| 2 | Gradient |
| 3 | Sparkle |
| 4 | Fire (Fire2012; gyro spin and MAX9814 energy modulate cooling and sparking) |
| 5 | Comet |
| 6 | Breathing |
| 7 | Strobe |
| 8 | Meteor |
| 9 | Wipe |
| 10 | Plasma |
| 11–15 | Audio (MAX9814): VU meter, pulse, rainbow, center burst, sparkle |
| 16 | Split spin |
| 17 | Theater chase |
| 18 | Retro strobe |
| 19 | Color fade (whole strip; also the no-SD fallback) |

Image slots the ESP32 will assign, load, or put in a sequence are **0–127**. The Teensy PSRAM array is `MAX_IMAGES` 128, matching that 7-bit sequence index. UART `0x0B` accepts the same 0–127 range. Web uploads start at slot 5 and stop at 127.

## Routes

| Method | Path |
|---|---|
| GET | `/` |
| GET | `/api/status` |
| GET | `/api/battery` |
| GET | `/api/battery/config` |
| POST | `/api/battery/config` |
| GET | `/api/spin` |
| GET | `/api/spin/config` |
| POST | `/api/spin/config` |
| GET | `/api/selftest` |
| POST | `/api/selftest` |
| POST | `/api/mode` |
| POST | `/api/brightness` |
| POST | `/api/framerate` |
| POST | `/api/power/mode` |
| POST | `/api/pattern` |
| POST | `/api/sequence` |
| GET | `/api/banks` |
| POST | `/api/banks/create` |
| POST | `/api/banks/save` |
| POST | `/api/banks/delete` |
| POST | `/api/banks/play` |
| POST | `/api/banks/control` |
| POST | `/api/banks/solo` |
| POST | `/api/image` |
| POST | `/api/live` |
| GET | `/api/sync/status` |
| POST | `/api/sync/discover` |
| GET | `/api/sync/data` |
| GET | `/api/device/config` |
| POST | `/api/device/config` |
| GET | `/api/hardware/leds` |
| POST | `/api/hardware/leds` |
| GET | `/api/wifi/status` |
| GET | `/api/wifi/scan` |
| POST | `/api/wifi/connect` |
| POST | `/api/wifi/disconnect` |
| GET | `/api/multipoi/status` |
| POST | `/api/multipoi/pair` |
| POST | `/api/multipoi/unpair` |
| POST | `/api/multipoi/syncmode` |
| POST | `/api/multipoi/peercmd` |
| GET | `/api/sd/list` |
| GET | `/api/sd/info` |
| POST | `/api/sd/delete` |
| POST | `/api/sd/rename` |
| GET | `/api/storage/sync` |
| POST | `/api/sd/starters` |
| POST | `/api/sd/load` |
| GET | `/api/sd/pattern/list` |
| POST | `/api/sd/pattern/save` |
| POST | `/api/sd/pattern/load` |
| GET | `/manifest.json` |
| GET | `/sw.js` |

Unmatched paths go to `handleNotFound`, which serves a SPIFFS file at that path when one exists, otherwise **404**.

## GET `/api/status`

No body.

```json
{
  "connected": true,
  "mode": 0,
  "index": 0,
  "brightness": 128,
  "framerate": 50,
  "sdCardPresent": false,
  "powerMode": 1,
  "count": 10
}
```

`connected` and `sdCardPresent` come from the Teensy status poll. `brightness` and `framerate` are the ESP32's copy (boot defaults 128 and 50). `powerMode` is 0–3 (boot default 1, balanced). `count` is the number of images this boot has uploaded, or **10** when that count is still 0. It is not the Teensy slot count and it is not 200.

## GET `/api/battery`

No body. The ESP32 sends UART `0x11` and waits up to 300 ms for the `0xBE` report. The numbers below are the defaults in `BatteryMonitor.h`.

```json
{
  "present": true,
  "pack": true,
  "voltage": 11.82,
  "current": 0.46,
  "power": 5.44,
  "percent": 42,
  "runtimeMinutes": 71,
  "low": false,
  "critical": false,
  "cutoffPending": false,
  "cutoffLatched": false,
  "shuntOhms": 0.1,
  "buckEnPin": 2
}
```

`present` is false when the Teensy has no sample (no INA219 at `0x40`, or the UART reply did not arrive). The body then also has `"error": "no battery reading"`. HTTP status is still **200**.

`pack` is false when the bus voltage is under 6 V. That is the bench-supply case: the chip can be alive while the XT60 is empty. `low` and `critical` stay false, and the Teensy does not cap brightness.

`voltage` is pack volts. `current` is amps leaving the pack (positive when Vin+ is on the battery side of the shunt). `power` is volts times amps. `percent` is a voltage estimate for a 3S pack, not coulomb counting. `runtimeMinutes` is −1 when current is under about 50 mA or there is no pack.

`low` means the pack is under the warn voltage (default 10.5 V, 3.5 V per cell) and the Teensy is capping FastLED brightness at 80. `critical` means under the critical voltage (default 9.6 V, 3.2 V per cell): the cap is 32 and the strip blinks dark for 120 ms every 2 s. `cutoffPending` means the pack has been under the cutoff voltage and the 3 second debounce has not finished. `cutoffLatched` means the Teensy has blanked the LEDs and driven pin 2 low. The thresholds themselves are on `GET /api/battery/config`. There is no BMS.

## GET `/api/battery/config`

No body. The ESP32 sends UART `0x12`. If the Teensy does not answer, the body is the compile-time defaults and `fromTeensy` is false. HTTP status is still **200**.

```json
{
  "warnVoltage": 10.5,
  "criticalVoltage": 9.6,
  "cutoffVoltage": 9.0,
  "cutoffEnabled": true,
  "capacityMah": 1300,
  "shuntOhms": 0.1,
  "cutoffDebounceMs": 3000,
  "buckEnPin": 2,
  "fromTeensy": true
}
```

`shuntOhms`, `cutoffDebounceMs`, and `buckEnPin` are firmware constants. POST cannot change them.

## POST `/api/battery/config`

```json
{
  "warnVoltage": 10.5,
  "criticalVoltage": 9.6,
  "cutoffVoltage": 9.0,
  "cutoffEnabled": true,
  "capacityMah": 1300
}
```

All five fields are required. Each voltage must be above 6.00 V and at most 12.60 V, and cutoff must be strictly below critical, which must be strictly below warn. Capacity is 100 to 20000 mAh. `cutoffEnabled` is a boolean. A bad body is **400** with `error`. The ESP32 checks first, then the Teensy checks again on UART `0x13`. Success is **200** and the same shape as GET, with the values rounded to centivolts and whole mAh. The Teensy writes them to EEPROM at address 16 (magic `0xB1`). A latched cutoff is not stored: recovery is a power cycle, and a pack that is still low starts the debounce again. Disabling the cutoff does not turn the regulator back on after it has already latched.

Current assumes a **0.1 Ω** shunt and calibration 4096 (100 µA per bit). The shunt saturates near 3.2 A. A module marked with a different shunt value will report the wrong current until `kIna219ShuntOhms` and `kIna219Calibration` change together.

## GET `/api/spin`

No body. The ESP32 sends UART `0x14` and waits up to 300 ms for the `0xBF` report.

```json
{
  "present": true,
  "sample": true,
  "syncEnabled": true,
  "tracking": true,
  "axis": "Z",
  "axisIndex": 2,
  "degPerSec": 720,
  "rpm": 120,
  "revPerSec": 2,
  "fullScaleDps": 2000
}
```

`present` is false when the GY-521 is not configured (no MPU-6050 at `0x68`, or the UART reply did not arrive). The body then also has `"error": "no spin reading"`. HTTP status is still **200**. `sample` is a reading newer than 250 ms. `tracking` means image columns are using that rate right now. `rpm` and `revPerSec` keep the gyro's sign; column timing uses the absolute rate. `fullScaleDps` is 2000. The axis names are X, Y, and Z for indexes 0, 1, and 2.

## GET `/api/spin/config`

No body. The ESP32 sends UART `0x15`. If the Teensy does not answer, the body is the compile-time defaults and `fromTeensy` is false. HTTP status is still **200**.

```json
{
  "syncEnabled": true,
  "autoPitch": true,
  "radiusCm": 60,
  "degreesPerColumn": 0.66,
  "minRateDegPerSec": 180,
  "ledPitchMm": 6.94,
  "axis": "Z",
  "axisIndex": 2,
  "fullScaleDps": 2000,
  "columnMinUs": 500,
  "columnMaxUs": 50000,
  "fromTeensy": true
}
```

`axis`, `ledPitchMm`, `fullScaleDps`, `columnMinUs`, and `columnMaxUs` are firmware constants. POST cannot change them. `degreesPerColumn` is the pitch timing uses. With `autoPitch` true it is computed from `radiusCm` so one column's arc equals `ledPitchMm` (144 LEDs/m). At 60 cm that is 0.66 degrees. The image tiles around the circle at that angle per column. It is not stretched to 360 degrees. The minimum rate is the spin below which the fixed frame delay stays in charge.

## POST `/api/spin/config`

```json
{
  "syncEnabled": true,
  "autoPitch": true,
  "radiusCm": 60,
  "degreesPerColumn": 0.66,
  "minRateDegPerSec": 180
}
```

All five fields are required. `radiusCm` is 10 to 150. `degreesPerColumn` is 0.2 to 10. `minRateDegPerSec` is 30 to 1500. `syncEnabled` and `autoPitch` are booleans. A bad body is **400** with `error`. The ESP32 checks first, then the Teensy checks again on UART `0x16`. Success is **200** and the same shape as GET. Degrees are rounded to 0.01. When `autoPitch` is true the returned `degreesPerColumn` is the radius-derived pitch, and the posted manual pitch is stored for when auto is turned off. The Teensy writes them to EEPROM at address 32 (magic `0xC6`, version 2). A magic `0xC5` record is ignored. The axis is not in the body.

Column time, while `tracking` is true, is `degreesPerColumn / abs(degPerSec)` seconds, clamped to 500–50000 µs. Image width is not part of that time. The column index wraps, so the bitmap repeats. Patterns, live frames, and the retro strobe do not use it.

## GET `/api/selftest`

No body. Returns the last bring-up result, or `ran: false` and `pass: null` before the first run. HTTP status is **200**.

```json
{
  "ran": true,
  "running": false,
  "pass": true,
  "token": 42,
  "buckDriven": false,
  "cutoffVolts": 9.0,
  "cutoffEnabled": true,
  "cutoffLatched": false,
  "brightness": 16,
  "whoAmI": 104,
  "busVolts": 11.82,
  "currentMa": 460,
  "shuntMv": 46,
  "gyroZDps": 1.2,
  "lines": ["SELFTEST DONE PASS"]
}
```

`lines` is the same PASS/FAIL text the Teensy prints on its USB serial. `buckDriven` is true only if the self-test itself drove Teensy pin 2, which fails the run. The cutoff fields are the live config. A latched cutoff is reported and is not cleared.

There is no button pin in the firmware, so a held button does not start this test.

## POST `/api/selftest`

No body. The ESP32 sends UART `0x17` with a one-byte token and waits for the Teensy reply `0xB4`. The LED walk takes about two seconds. The HTTP call waits up to 8 seconds. The body is the same shape as GET. **504** means the Teensy sent no finished report. The walk uses brightness 16 and does not raise `MAX_BRIGHTNESS`. The handler does not drive pin 2.

USB serial on either board accepts a line `selftest`. On the ESP32 that line sends the same UART command. On the Teensy it runs the steps locally, and the UART step fails until an ESP32 ping arrives.

## POST `/api/mode`

```json
{ "mode": 2, "index": 0 }
```

Both fields are optional. Omitted fields stay at the ESP32's current values, and those current values are what is sent. Invalid JSON is **400** `{"error":"Invalid JSON"}`. A missing body is **400** `{"error":"No data"}`. There is no range check.

Success: **200** `{"status":"ok"}`. UART `0x01` with `[mode][index]`. Mode 2 with index `255` auto-cycles active pattern slots. In mirror mode the leader publishes this on the show heartbeat.

## POST `/api/brightness`

```json
{ "brightness": 128 }
```

`brightness` is required. Missing or non-integer: **400** `{"error":"Invalid data"}`.

The value is clamped to `MAX_BRIGHTNESS` (199) and forwarded. A larger integer becomes 199. A negative integer becomes 0. The Teensy clamps the UART byte again before `FastLED.setBrightness`. At 199, 64 LEDs at full white are 3840 × 199 / 255 = 2996 mA. A power-mode change can lower the stored brightness later (see below).

Success: **200** `{"status":"ok"}`. UART `0x06`. In mirror mode the leader publishes the clamped value on the show heartbeat.

## POST `/api/framerate`

```json
{ "framerate": 60 }
```

`framerate` is required. Missing or non-integer: **400** `{"error":"Invalid data"}`.

The integer is clamped to **10–1000** FPS and sent as big-endian FPS (UART `0x07`, two bytes). A value below 10 becomes 10. A value above 1000 becomes 1000. The Teensy clamps the same range again and sets its delay to `1000 / fps` milliseconds (1 ms at 1000 FPS). Missing or non-integer: **400** `{"error":"Invalid data"}`.

Success: **200** `{"status":"ok","framerate":N,"requested":R,"clamped":true|false}`. `framerate` is the value stored and sent. In mirror mode the leader publishes this on the show heartbeat.

## POST `/api/power/mode`

The handler searches the raw body for the text `"mode":` and then a quoted string. It is not a general JSON parse. These strings are accepted:

| `mode` | `powerMode` | ESP32 CPU | FPS sent | Brightness cap |
|---|---|---|---|---|
| `performance` | 0 | 240 MHz | 1000 | 199 |
| `balanced` | 1 | 160 MHz | 60 | 199 |
| `powersave` | 2 | 80 MHz | 30 | 180 |
| `ultrasave` | 3 | 80 MHz | 15 | 80 |

Unknown text: **400** `{"error":"Unknown mode"}`. No `"mode":` field: **400** `{"error":"No data"}`.

On success the ESP32 sets its CPU frequency, stores the FPS, and sends UART `0x07`. If the current brightness is above the cap, it lowers `state.brightness` and sends UART `0x06`. A later `POST /api/brightness` can raise it again, up to 199. It does not stay at the power-mode cap.

Success body:

```json
{"status":"ok","mode":"powersave","cpu_mhz":80,"framerate":30,"max_brightness":180}
```

The power-mode name itself is not broadcast. The FPS write, and a brightness write when the cap hits, are broadcast in mirror mode.

## POST `/api/pattern`

```json
{
  "index": 0,
  "type": 0,
  "color1": {"r": 255, "g": 0, "b": 0},
  "color2": {"r": 0, "g": 0, "b": 255},
  "speed": 50
}
```

Defaults when a field is missing: `index` 0, `type` 0, `speed` 50, color1 red, color2 blue. Each channel is a byte.

`index` and `type` above 18 are **clamped to 18**. They are not rejected. JSON that does not parse: **400** `{"error":"No data"}` (including a body that is present but invalid).

Success: **200** `{"status":"ok"}`. UART `0x03`, nine bytes: `[index][type][r1][g1][b1][r2][g2][b2][speed]`. In mirror mode the leader publishes this on the show heartbeat. This route does not switch the display to pattern mode; send `POST /api/mode` with `"mode": 2` and the same index.

For type 4 (Fire), `speed` is the base sparking. The Teensy then lowers cooling and raises sparking from the live GY-521 rate and from MAX9814 energy on A0. There is no extra fire field on this route. A missing gyro or a quiet mic leaves that base fire.

## POST `/api/sequence`

```json
{
  "index": 1,
  "loop": true,
  "items": [
    {"kind": "image", "index": 5, "duration": 2000},
    {"kind": "pattern", "index": 0, "duration": 1000}
  ]
}
```

| Field | Rule |
|---|---|
| `index` | Sequence slot. Default 1. **0 is rejected** (demo sequence). **5 or more is rejected.** Valid user slots are 1–4. |
| `loop` | Default true. |
| `items` | Required, at least one. Only the first **10** are sent; extras are dropped with no error. |
| `kind` | `"pattern"` or anything else (treated as an image). Default `"image"`. |
| image `index` | 0–127. Outside that range: **400**. |
| pattern `index` | 0–19. Outside that range: **400**. |
| `duration` | Milliseconds. Default 2000. Values under 100 are raised to 100. |

Success: **200** `{"status":"ok","seqIndex":1,"itemCount":2}`. UART `0x04`. The Teensy stores the sequence in RAM and replaces `/poi_sequences/default.seq` only after the new record is fully written, then reloads that file on boot. This route does not start playback. Send `POST /api/mode` with `"mode": 3` and the sequence index. In mirror mode the same sequence body is also copied to each paired peer over ESP-NOW.

## POST `/api/image`

Multipart upload, not JSON. The filename is parsed as `image_<width>x<height>.rgb`. If that parse fails, width and height stay at the previous values, or **32×32** on the first upload. The raw RGB must fit in the 76,800-byte buffer (400×64×3). A larger declared size, or a body that grows past that buffer, ends with **413** `{"error":"Image dimensions exceed firmware limits"}`. A body shorter than one row is **400**. An aborted upload is **500** `{"error":"Upload aborted"}`.

The pixel bytes are raw RGB888, `width * height * 3`, top row first. If fewer complete rows arrive, height is reduced to the rows that did. Before the UART frame, the handler scales the picture to the 32-pixel strip: height becomes 32 and width scales by the same factor, capped at 400. When the width cap binds, height shrinks so the aspect ratio holds. The scaler also reverses rows, so UART row 0 is the bottom of the picture (LED 0) and the last row is the top (LED 31). The JSON reports the scaled size.

Slot assignment: `nextImageSlot` starts at **5** each boot (0–4 are the demo slots). It increments through **127**, then wraps to 5. Optional form fields: `slot=<0-127>` stores into that exact slot (an out-of-range slot is **400**), `id=<stem>` names the SD file, and `show=0` stores without switching the display. Every upload persists to `/poi_images/<id>.pov` when the card is present. The response includes the slot and id:

```json
{"status":"ok","slot":5,"id":"up01234","width":64,"height":32}
```

`width` and `height` are the scaled size sent to the Teensy, not the file that was posted. A 128×64 upload is stored as 64×32.

The handler names the file with UART `0x0C` and uploads with `0x02`. The Teensy writes the native `.pov` when the card is present and does not change the picture on the strip. Unless `show=0`, the handler then shows that stem with UART `0x24` (user slots) or `0x01` (demo slots 0–4). A rejected upload or `show=0` leaves the default SD shuffle or the current picture running. In mirror mode the scaled RGB is also copied to each paired peer over ESP-NOW.

The Teensy pixel array is 400 columns by **32** rows (`IMAGE_HEIGHT`). `receiveImage()` drops a frame whose width or height is outside that array, so a bad UART frame cannot write past row 31.

## Bank playlists

A bank is a saved, editable playlist of SD image ids and generated patterns. Banks persist on the Teensy SD card (`/poi_banks/banks.json`); reflashing ESP32 SPIFFS does not wipe them. At most 16 banks, 32 entries per bank, entry durations 250 ms–1 h (clamped). An entry is `{"kind":"image","id":"<stem>","name":...}`, `{"kind":"generated","ref":<type 0-19>,"name":...}` (4 Fire, 11 VU meter, 13 audio rainbow, 15 audio sparkle, 19 color fade), or `{"kind":"blackout","ref":0,"name":...}`. A missing card makes bank create/save/play return **503**. With no bank selected, the Teensy default show plays every SD image.

The ESP32 owns a selected bank's playback clock. Loading a bank starts playback immediately from a snapshot: editing the playing bank saves the edit but does not disturb playback until reload. Each entry is cued to the Teensy with UART `0x18` and mirrored to a paired poi as an ESP-NOW bank cue. Direct display routes (`/api/mode`, `/api/pattern`, `/api/sequence`, `/api/image` with show, `/api/live`, `/api/sd/load`) and peer-applied show changes stop the local bank clock after the request is valid.

### GET `/api/banks`

Returns `{"banks":[...],"playback":{...}}`. Each bank has `id`, `name`, `intervalMs` (the default entry duration), `mode` (`in-order` or `random`), `loop`, `entries`, and `version`. An entry may include `durationMs` to override the bank default. An entry with no `durationMs` follows `intervalMs`, including after that default is changed. Older saved banks may still have had `kind` `standard` or `show`; load drops that field. Playback reports `active`, `paused`, `solo`, `bankId`, `bankName`, `index`, `count`, `entryName`, `entryDurationMs`, `remainingMs`, and the live `mode`/`loop`/`intervalMs` overrides.

A fresh card starts with an empty bank list. The Teensy default show plays whatever `.pov` files are already in `/poi_images`.

### POST `/api/banks/create`

An empty body, or `{"name":"..."}`, creates an empty bank with a 10 s default duration, in-order mode, and loop on, and returns `{"status":"ok","bank":{...}}`. The web UI opens its editor page immediately with the rename field focused. A 17th bank is **400**.

### POST `/api/banks/save`

`{"bank":{...}}` validates and saves the whole bank (rename, default duration, mode, loop, entry order, optional per-entry `durationMs`), bumps `version`, and returns the saved bank plus playback state. Omit an entry's `durationMs` to clear an override back to the bank default. Unknown id is **404**; invalid mode or entry refs, or more than 32 entries, is **400** and leaves the saved bank untouched. A failed SD write returns **500** and restores the previous RAM copy.

### POST `/api/banks/delete`

`{"id":"..."}` deletes the bank and returns the bank list plus playback state. If that bank is playing, playback stops only after the SD write succeeds. A failed write returns **500** and leaves the saved list and RAM copy unchanged. Unknown id is **404**.

### POST `/api/banks/play`

`{"id":"..."}` loads the bank and starts playback: first entry in order, or a random entry in random mode. Each entry holds for its own `durationMs` when set, otherwise for the bank `intervalMs`. After that hold, in-order playback advances and loops back to the beginning when `loop` is on. Random mode picks the next entry from the same bank (no immediate repeat when the bank has more than one entry). A non-looping bank stops on blackout at the end. Empty bank is **400**; unknown id is **404**; a missing Teensy ack is **504**.

### POST `/api/banks/control`

`{"action":"pause"|"resume"|"stop"|"next"|"prev"|"settings"}`. Pause freezes the entry timer; resume continues the same entry for its remaining time. Next/prev jump immediately and restart the full interval (next draws a new random entry in random mode; prev is in-order index−1). Stop ends the bank and returns the Teensy to the default SD shuffle or color fade. Optional live overrides `mode`, `loop`, and `intervalMs` are session-only and apply from the next entry boundary. A live `intervalMs` changes the hold only for entries that have no `durationMs` override. The transport random switch is this live `mode` override; the saved bank mode is what the next load uses. Control with nothing playing (except stop) is **400**.

### POST `/api/banks/solo`

`{"entry":{"kind":"generated","ref":4,"name":"Fire"}}` or an image entry with `"id"` plays one item immediately, solo, outside any bank. It runs until a bank is loaded, stop is sent, or a direct display command takes over.

### POST `/api/sd/starters`

Writes the optional starter images `starter-a1` … `starter-a13` onto the card if they are not already there. Boot does not do this. A missing card or Teensy reject is an error.

## POST `/api/live`

```json
{"pixels": [{"r": 255, "g": 0, "b": 0}]}
```

Pixels are RGB bytes. Only the first `displayLeds()` pixels are used (`numLeds - sacrificialLeds`, at most 32). Missing channels default to 0. A body that is present but not valid JSON still returns **200** `{"status":"ok"}` and sends a black frame. A missing body is **400** `{"error":"No data"}`.

UART `0x05`. This route does not set mode 4. The Teensy shows `liveBuffer` only when the current mode is 4. Live frames are high-rate and the Teensy does not ack `0x05`, so the handler returns after the UART write. A busy writer is **503**.

## Hardware LEDs

### GET `/api/hardware/leds`

```json
{"numLeds": 32, "sacrificialLeds": 0, "displayLeds": 32, "displayLedStart": 0}
```

Loaded from NVS keys `hw_numLeds` and `hw_sacLeds` (defaults 32 and 0). Out-of-range saved values are corrected at boot.

### POST `/api/hardware/leds`

```json
{"numLeds": 32, "sacrificialLeds": 0}
```

Either field may be omitted. `numLeds` must be **2–32** and `sacrificialLeds` must be **less than `numLeds`**. Otherwise **400** with `{"error":"numLeds must be 2-32 and sacrificialLeds must be less than numLeds"}`.

Success returns the same four fields as GET, plus `"status":"ok"`. Values are stored in NVS and sent as UART `0x09`.

## WiFi station

### GET `/api/wifi/status`

```json
{
  "apIp": "192.168.4.1",
  "apSsid": "POV-POI-WiFi",
  "staConnected": false,
  "staIp": "",
  "savedSsid": ""
}
```

`mdnsName` is included only when mDNS started.

### GET `/api/wifi/scan`

Asynchronous. The first call (and any call while a scan is running) returns **200** `{"scanning": true}`. When the scan finishes:

```json
{"scanning": false, "networks": [{"ssid": "example", "rssi": -40, "secure": true}]}
```

At most 20 networks (`MAX_SCAN_RESULTS`). Hidden networks are included in the scan.

### POST `/api/wifi/connect`

```json
{"ssid": "example", "password": "secret"}
```

`ssid` is required and must be non-empty after trim. `password` is optional and defaults to `""`. Missing body: **400** `{"error":"No data"}`. Missing ssid: **400** `{"error":"Missing ssid"}`. Empty ssid: **400** `{"error":"SSID cannot be empty"}`.

Success: **200** `{"status":"ok","message":"Connecting to network. Check /api/wifi/status for result."}`. Credentials are stored (`sta_ssid`, `sta_password`) and `WiFi.begin` is called. The HTTP response does not wait for association.

### POST `/api/wifi/disconnect`

No body. Disconnects STA and deletes the saved SSID and password.

**200** `{"status":"ok","message":"Disconnected and credentials cleared"}`.

## Device config

### GET `/api/device/config`

```json
{
  "deviceId": "AA:BB:CC:DD:EE:FF",
  "deviceName": "POV Poi EE:FF",
  "syncGroup": "",
  "autoSync": false,
  "syncInterval": 30000
}
```

`deviceId` defaults to the WiFi MAC. `autoSync` defaults to false. `syncInterval` is milliseconds (default 30000). `syncGroup` is stored and is **not** read by the ESP-NOW pairer.

### POST `/api/device/config`

Optional fields: `deviceName` (string), `syncGroup` (string), `autoSync` (boolean). `deviceId` and `syncInterval` in the body are ignored. Missing body: **400** `{"error":"No data"}`. Invalid JSON: **400** `{"error":"Invalid JSON"}`.

Success: **200** `{"status":"ok","message":"Configuration updated"}`. Name, group, and auto-sync are written to NVS.

## SD card

The ESP32 does not mount the card. These routes send UART commands. `sdCardPresent` is whatever the last Teensy status poll said.

| Route | Card check | Success body | Failure |
|---|---|---|---|
| GET `/api/sd/list` | yes | `{"files":["name", ...]}` | **200** `{"error":"SD card not present","files":[]}` or `{"error":"Failed to read response","files":[]}` |
| GET `/api/sd/info` | no UART call | `present`, `totalSpace` 0, `freeSpace` 0, `spaceAvailable` false, `note` | always **200**. Space is not read. Teensy `0x23` is not sent. |
| POST `/api/sd/delete` | none | `{"status":"ok","sync":"queued"}` | **400** if `filename` is missing. **504** if the Teensy does not ack. `sync` is `solo`, `queued`, `offline`, `failed`, or `conflict`. |
| POST `/api/sd/rename` | none | `{"status":"ok","sync":"queued"}` | **400** if `from` or `to` is missing or not a valid stem. **500** if the rename fails. Bank entries that named the old stem are rewritten. |
| GET `/api/storage/sync` | none | `{"sync":"solo"}` | always **200**. Also `synced`, `queued`, `offline`, `failed`, `conflict`. |
| POST `/api/sd/load` | none | `{"status":"ok","slot":N}` | **400** if `filename` is missing, or if `slot` is present and not an integer 0–127. **504** if the Teensy does not ack |
| POST `/api/sd/starters` | none | `{"status":"ok"}` | **504** if the Teensy does not ack. Boot does not install these files. |
| GET `/api/sd/pattern/list` | yes | `{"presets":["name", ...]}` | **200** with `error` and `"presets":[]` |
| POST `/api/sd/pattern/save` | **503** if absent | `{"status":"ok"}` | **400** if `name` is missing or not `[A-Za-z0-9_-]{1,31}` |
| POST `/api/sd/pattern/load` | **503** if absent | `{"status":"ok"}` | same name rules |

Delete and load accept `{"filename":"name.pov"}`. A trailing `.pov` and any directory prefix are stripped. The stem is truncated to 32 bytes. Delete and load wait for the Teensy ack. A missing ack is **504**. The ack means the Teensy handled the command, not that a later directory listing already shows the change.

Load also accepts `"slot"`. An explicit slot must be an integer from **0 to 127**; any other value is **400**. When `slot` is omitted, the ESP32 uses the next user slot (**5–127**, the same counter as image upload) and advances that counter. It does not default to demo slot **0**. After a successful load the ESP32 stops any bank playback and sends mode 1 for that slot. Demo pictures that exist only in RAM are not SD images.

Pattern save and load use `{"name":"preset"}`.

## Legacy HTTP sync

These routes are separate from `/api/multipoi/*`. They keep an mDNS peer table in RAM (at most 5). They do not copy images, patterns, or settings. `syncGroup` is not used to filter peers. `POST /api/sync/push` and `POST /api/sync/execute` are removed. A request to either path is **404**. Live copy is ESP-NOW mirror mode.

### GET `/api/sync/status`

`deviceId`, `deviceName`, `syncGroup`, `autoSync`, `syncInterval` (milliseconds), and `peers[]` of `deviceId`, `deviceName`, `ipAddress`, `lastSeen` (`millis()` of the last mDNS sighting, not a Unix time), `online`.

### POST `/api/sync/discover`

Runs mDNS discovery and returns **200** `{"status":"ok","peersFound":N,"peers":[...]}` with `deviceId`, `deviceName`, and `ipAddress`.

### GET `/api/sync/data`

`deviceId`, `deviceName`, a **hardcoded** `images` list (ids 0–2), a **hardcoded** `patterns` list (ids 0–17, pattern 18 omitted), and `settings` from the live ESP32 state (`brightness`, `framerate`, `mode`, `index`, `timestamp` = `millis()`).

## ESP-NOW multi-poi

Behavior and its limits are in [POI_PAIRING.md](POI_PAIRING.md). The HTTP surface:

### GET `/api/multipoi/status`

```json
{
  "syncMode": "mirror",
  "localName": "POV Poi EE:FF",
  "localMac": "AA:BB:CC:DD:EE:FF",
  "hasPairedPeer": false,
  "autoPair": false,
  "role": "solo",
  "isLeader": true,
  "sendsClock": false,
  "stateSeq": 0,
  "lastAppliedSeq": 0,
  "pairingWindowMs": 30000,
  "pairingWindowOpen": false,
  "pairingWindowRemainingMs": 0,
  "showMode": 0,
  "showIndex": 0,
  "showBrightness": 128,
  "showFps": 50,
  "peers": []
}
```

`syncMode` is `"mirror"` or `"independent"`. `hasPairedPeer` is true only when a peer is both paired and online (a heartbeat within 10 s). `autoPair` defaults to false. `role` is `solo` (no saved peer), `leader` (lowest MAC), or `follower`. `sendsClock` is true only for the leader in mirror mode with a saved peer. `stateSeq` is the leader's show sequence. `lastAppliedSeq` is the last leader sequence this poi applied (0 after boot until a heartbeat arrives). `showBrightness` is at most 199.

These fields are the future sync-screen controls. The page is not built in this firmware. See [POI_PAIRING.md](POI_PAIRING.md).

Each peer has `name`, `mac`, `state` (0 none, 1 discovering, 2 pair-sent, 3 paired — only 3 is assigned by the pairer), `online`, `mode`, `index`, `brightness`.

### POST `/api/multipoi/pair`

No body. Opens a 30 second pairing window and broadcasts a pair request. **200** `{"status":"ok","message":"Pairing window open","windowMs":30000}`. The other poi accepts a new MAC only while its window is also open. The response does not mean a peer answered.

### POST `/api/multipoi/unpair`

Optional `{"index": 0}` unpairs that peer and returns `{"status":"ok"}`. No body, or a body without an integer `index`, unpairs everyone: `{"status":"ok","message":"All peers unpaired"}`.

### POST `/api/multipoi/syncmode`

`{"mode": "mirror"}` or `{"mode": "independent"}`. Numeric `0` and `1` are also accepted. Missing body: **400** `{"error":"No data"}`. Missing mode: **400** `{"error":"Missing mode"}`. Anything else: **400** `{"error":"Invalid mode (use mirror or independent)"}`.

Success: `{"status":"ok","syncMode":"mirror"}`. The mode is saved in ESP32 Preferences. Independent mode clears the Teensy clock offset.

### POST `/api/multipoi/peercmd`

```json
{"peer": 0, "cmd": "brightness", "brightness": 128}
```

`peer` is required (index into the peer array). `cmd` is `mode`, `pattern`, `brightness`, or `framerate`.

| `cmd` | Fields | Defaults |
|---|---|---|
| `mode` | `mode`, `index` | 0, 0 |
| `pattern` | `index`, `type`, `color1`, `color2`, `speed` | 0, 0, red, blue, 50 |
| `brightness` | `brightness` | 128 |
| `framerate` | `framerate` | 50 |

Pattern index and type are **not** clamped on this route. Unknown `cmd`: **400** `{"error":"Unknown cmd"}`. Success: **200** `{"status":"ok"}` even if `peer` is out of range (the send is then a no-op). The command goes to that peer over ESP-NOW as a unicast `MSG_SET_*`. The receiver applies it only in independent mode. It is not applied to the local Teensy.

## Static files

GET `/` serves SPIFFS `/index.html` when that file exists, otherwise the PROGMEM page in the sketch.

GET `/manifest.json` and GET `/sw.js` return strings embedded in the sketch.

## Known gaps

- `"status": "ok"` is not a confirmed result from the Teensy or from a peer.
- No authentication. CORS is open.
- No WebSocket and no rate limit. `GET /api/battery` reports the pack. The cutoff, when enabled, can shut the buck off.
- `GET /api/status` `count` is not image capacity.
- `GET /api/sd/info` does not report card capacity.
- Image slots above 127 are not reachable from these routes.
- Mirror copies HTTP image and sequence uploads over ESP-NOW. It does not copy live frames or an SD load.
- `POST /api/power/mode` depends on the substring `"mode":` in the body.
