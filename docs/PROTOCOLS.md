# Protocols

How the pieces talk. The bytes below are what `firmware/teensy_firmware/teensy_firmware.ino` parses. Older copies of this file described newline-terminated text such as `MODE:PATTERN`. The firmware does not parse that.

## UART

| | |
|---|---|
| Baud | 115200 |
| Format | 8N1, no flow control |
| Levels | 3.3 V both sides, direct wires |
| Teensy TX1 pin 1 | ESP32-S3 GPIO 16 RX |
| Teensy RX1 pin 0 | ESP32-S3 GPIO 17 TX |

### Frame

```
0xFF  CMD  LEN  DATA…  0xFE
```

- `0xFF` starts a frame. The length field sizes the frame. `0xFE` is the trailer and is accepted only after that many payload bytes. A pixel, a color channel, or any other payload byte of `0xFE` does not end the frame. The same rule is how the ESP32 reads a reply whose size it knows (`0xBE` is 8 bytes, `0xB1` is 9, `0xBF` and `0xB2` are 8, `0xB4` is its length byte plus 24). There is no extra checksum byte. Existing tools keep this layout.
- A partial frame that sits idle for 50 ms is dropped. The parser then waits for the next `0xFF`. A length that cannot fit the buffer, or a trailer that is not `0xFE` after the counted bytes, also resets the parser and hunts for `0xFF`. If that hunt finds a start marker already in the buffer, those bytes become the next frame. A dropped start byte is ignored until a later `0xFF`.
- For every command except image upload (`0x02`), `LEN` is one byte and is the payload length. The frame is `4 + LEN` bytes, trailer included.
- For `0x02`, the two bytes after the command are a 16-bit pixel-byte count (high byte first). That count does not include the four dimension bytes. The frame is `9 + count` bytes: start, command, two length bytes, width and height as little-endian uint16, the RGB bytes, then `0xFE`.

Image upload layout, from `receiveImage()`:

```
0xFF  0x02  len_hi  len_lo  width_lo  width_hi  height_lo  height_hi  RGB…  0xFE
```

RGB is row-major. Row 0 is the bottom of the picture and is copied to LED 0. The ESP32's `POST /api/image` body is top-first; `scalePovImageRow` flips it before this frame. The Teensy does not flip a `0x02` payload again.

### Commands the Teensy handles

| CMD | Meaning | Payload |
|---|---|---|
| `0x01` | Set mode | mode, index. Mode 2 with index `0xFF` auto-cycles active pattern slots (4 s each) from the synced millisecond clock. Status then reports index 255. Any other pattern index shows that slot. |
| `0x02` | Upload image | 16-bit length, then width, height, RGB. Stores the frame and, when the card is present, writes `/poi_images/<id>.pov`. Does not stop the default show or change the picture on the strip. A later `0x01` or `0x24` shows it. |
| `0x03` | Upload pattern | 9 bytes: slot, type, r1, g1, b1, r2, g2, b2, speed. Slot and type are 0–19. |
| `0x04` | Upload sequence | sequence body. `seqIndex` 0–4, `count` 1–10, then that many item/duration triples. A bad index, count, short payload, or pattern index above 19 is dropped. A valid upload writes `/poi_sequences/default.tmp`, then replaces `/poi_sequences/default.seq` only after that write is complete. Boot reload accepts only a file whose size is exactly one SEQ1 record, and it restores `default.bak` or a complete `default.tmp` if `default.seq` is missing. |
| `0x05` | Live frame | RGB for the current display height |
| `0x06` | Brightness | One byte. Both sides clamp it to `MAX_BRIGHTNESS` (199). |
| `0x07` | Frame rate | uint16 FPS, big-endian, clamped to 10–1000. A 1-byte payload is a legacy delay in milliseconds, clamped to 1–100. |
| `0x08` | Synced millisecond clock | int32 milliseconds, big-endian. The Teensy latches `offset = received - millis()`. Payload `0` clears the offset. |
| `0x09` | LED config | physical LED count, sacrificial count |
| `0x0A` | Read LED config | none. Reply is `0xFF 0xBD num sacrificial display 0xFE` |
| `0x0B` | Next image slot | slot index. The Teensy accepts `0 .. MAX_IMAGES-1` (0–127 on the PSRAM build) and resets the slot to 0 after the next `0x02`. Sequence items store an image index in 7 bits, so every allocated slot can be played from a sequence. |
| `0x0C` | Next image upload id | `idLen` then that many stem bytes. The next `0x02` writes `/poi_images/<id>.pov` when the card is present. |
| `0x10` | Status | none |
| `0x11` | Battery | none. Reply is `0xFF 0xBE` then 8 bytes then `0xFE` |
| `0x12` | Battery limits | none. Reply is `0xFF 0xB1` then 9 bytes then `0xFE` |
| `0x13` | Set battery limits | 9 bytes: warn, critical, and cutoff as uint16 centivolts big-endian, then cutoff enabled (0 or 1), then capacity mAh uint16 big-endian. Ack `0xAA` on success, `0xFF 0xAB 0x13 0xFE` on reject |
| `0x14` | Spin rate | none. Reply is `0xFF 0xBF` then 8 bytes then `0xFE` |
| `0x15` | Spin settings | none. Reply is `0xFF 0xB2` then 8 bytes then `0xFE` |
| `0x16` | Set spin settings | 7 bytes: sync enabled (0 or 1), auto pitch (0 or 1), radius cm, column pitch uint16 centidegrees big-endian, minimum rate in deg/s uint16 big-endian. Ack `0xAA` on success, `0xFF 0xAB 0x16 0xFE` on reject |
| `0x17` | Bring-up self-test | One token byte. The token may be `0xFE`, so the frame is sized by `LEN`, same as `0x16`. No `0xAA` ack. The Teensy answers with `0xB4` reports while the run is going and one more when it finishes. |
| `0x18` | Bank playlist entry / transport | Entry: `[0][kind][index][count][durationMs BE32][ref][idLen][id...]`. Kind `0` blackout, `1` SD image (id is the file stem), `2` generated pattern type (ref 0–19). Pause `1`, resume `2`, stop `3` are one-byte payloads. Preload is `[4][idLen][id...]`. Stop resumes the Teensy default show. Invalid payloads are rejected `0xFF 0xAB 0x18 0xFE`. |
| `0x19` | Bank file on SD | Read `[0][offset BE16][max]` replies `0xFF 0xC5 LEN` then total, offset, chunk. Write begin `[1][len BE16]` accepts 1–24000 bytes only; a rejected begin clears the write length. Chunks must fit that length and the 24000-byte buffer. Write begin/chunk/commit and install-starters (`4`) ack `0xAA`. |
| `0x20` | Save image to SD | filename length, filename, image slot |
| `0x21` | List SD images | none |
| `0x22` | Delete SD image | filename. Ack `0xAA` only when the file and its `.bak` are gone. A failed removal rejects `0xFF 0xAB 0x22 0xFE`. |
| `0x23` | SD card info | none |
| `0x24` | Load SD image into a slot | filename, slot |
| `0x25` | Paired storage file | Read `[1][kind][nameLen][name][offset BE16][max]` and stat `[9][kind][nameLen][name]` reply `0xFF 0xC6 LEN` plus the counted body. Write begin `[2]…[len BE16]`, chunk `[3][offset BE16][n][bytes]`, commit `[4]`, delete `[5]…`, and image rename `[6][fromLen][from][toLen][to]` ack `0xAA` or reject `0xAB`. Kind 1 image, 2 pattern, 3 banks, 4 sequence, 5 manifest. A bank write is 1–24000 bytes. Commit writes a temporary file, moves the current file to `.bak`, then installs the temporary file. A failed install restores the backup. |
| `0x30` | Pattern preset | subcommand, then a name for save, load, and delete |

`0x20`–`0x30` are compiled in because `SD_SUPPORT` is defined. SD paths are `/poi_images/*.pov`, `/poi_patterns/*.pat`, `/poi_sequences/default.seq`, `/poi_banks/banks.json`, and `/poi_sync/manifest.bin`. Manifest version 2 stores a revision clock after the record count. Version 1 still loads. ESP-NOW content begin (`0x50`) carries the image stem so the follower stores the same file. Storage ops use `MSG_STORE_OP` (`0x53`).

Bank playlists: saved banks live on the Teensy SD card (`/poi_banks/banks.json`). The ESP32 reads and writes that file with `0x19`. Loading a bank starts playback; the ESP32 cues one entry at a time with `0x18` and mirrors that cue to a paired poi over ESP-NOW `MSG_BANK_CUE` (`0x14`). The Teensy switches immediately: blackout is mode 0, an image entry loads the named SD file, and a generated entry renders by type from an ephemeral pattern. Stop resumes the default show: every catalogued SD image for 30 s, random next, or the color-fade fallback. A plain `0x01` mode command clears the Teensy bank entry. Bounds and payload validation live in `firmware/teensy_firmware/BankPlaylist.h`.

`0x17` does not send `0xAA`. The reply is `0xFF 0xB4 24` then 24 bytes then `0xFE`. The length byte is required because the token and the signed readings can be `0xFE`.

| Offset | Field |
|---|---|
| 0 | `1` while the run is still going, `0` when it is finished |
| 1 | `0` still running, `1` pass, `2` fail |
| 2 | INA219 `0x40`: `0` not run, `1` found, `2` missing |
| 3 | GY-521 `0x68`, same codes |
| 4 | INA219 reading: `0` not run, `1` pass, `2` fail |
| 5–6 | Bus voltage, int16 centivolts, big-endian |
| 7–8 | Current, int16 milliamps, big-endian |
| 9–10 | Shunt, int16 millivolts, big-endian |
| 11 | WHO_AM_I byte, or `0` if the read failed |
| 12 | Gyro step: `0` not run, `1` pass, `2` fail |
| 13–14 | Gyro Z, int16 tenths of a degree per second, big-endian |
| 15 | LED step, same codes. Pass means the 32-LED walk and the red/green/blue hold finished |
| 16 | Brightness used for that walk. The sketch uses 16 |
| 17 | UART step. Pass means this report is the echo of an `0x17` token |
| 18 | SD step. Pass means the root directory opened |
| 19–20 | Cutoff voltage, uint16 centivolts, big-endian |
| 21 | Bit 0 cutoff enabled, bit 1 cutoff latched |
| 22 | `1` if the self-test drove pin 2. The runner writes `0`. A `1` fails the run |
| 23 | Token from the `0x17` payload |

A pass needs every step code to be `1`, `buckDriven` at byte 22 to be `0`, and the brightness byte to be at or under 199. The INA219 step passes when the bus is from 0.50 V to 26.00 V, the current is within ±3200 mA, and the shunt is within ±320 mV. WHO_AM_I must be `0x68`. A gyro Z of 0 still passes. The self-test does not call `pinMode` or `digitalWrite` on pin 2.

`0x11` does not send the `0xAA` ack. The Teensy answers with one framed report:

```
0xFF  0xBE  flags  v_hi  v_lo  i_hi  i_lo  percent  rt_hi  rt_lo  0xFE
```

| Field | Encoding |
|---|---|
| `flags` | bit0 sample valid, bit1 low (brightness cap), bit2 critical (cap and blink), bit3 pack voltage is at least 6 V, bit4 cutoff debounce in progress, bit5 cutoff latched |
| voltage | uint16 centivolts, big-endian. 1182 means 11.82 V |
| current | int16 milliamps, big-endian. Positive means current leaving the pack |
| `percent` | 0–100, from pack voltage. Not a coulomb count |
| runtime | int16 minutes, big-endian. −1 if there is no pack or the current is under 50 mA |

No sample (chip missing, or it has not been read yet) is flags `0x00` and zeros, with runtime −1. A bus voltage under 6 V still sets bit0 and reports the voltage, and leaves bit3, bit4, and bit5 clear so the warning and the cutoff stay off.

`0x12` returns the live limits, not the compile-time defaults, once a valid set has been stored:

```
0xFF  0xB1  warn_hi warn_lo  crit_hi crit_lo  cut_hi cut_lo  enabled  mah_hi mah_lo  0xFE
```

Voltages are uint16 centivolts, big-endian. `enabled` is 0 or 1. Capacity is uint16 mAh, big-endian. The Teensy rejects `0x13` unless cutoff < critical < warn, each voltage is above 6.00 V and at most 12.60 V, and capacity is 100–20000 mAh. A rejected set does not change EEPROM. A latched cutoff is RAM only: a power cycle clears it, and a pack that is still under the cutoff starts the 3 second debounce again.

When the debounce expires the Teensy sends one unsolicited `0xFF 0xBC 0x01 0xFE`, flushes the UART, then drives pin 2 low in the default breadboard mode (high in carrier mode, `teensy41_carrier`, where the carrier's EN latch turns the buck off). The ESP32 drains an unexpected `0xBC` while waiting for another reply so the next `0xBE` stays aligned. Both boards lose 5 V when EN falls, so the useful notice is bit4 during the debounce.

`0x14` does not send the `0xAA` ack. The report is:

```
0xFF  0xBF  flags  axis  dps_hi  dps_lo  rpm10_hi  rpm10_lo  rev100_hi  rev100_lo  0xFE
```

| Field | Encoding |
|---|---|
| `flags` | bit0 gyro configured, bit1 fresh sample, bit2 speed sync enabled, bit3 column timing is following the gyro |
| `axis` | 0 = X, 1 = Y, 2 = Z. Compile-time `GYRO_SPIN_AXIS`. Default 2 |
| deg/s | int16, big-endian, smoothed. Sign is the gyro sign. Timing uses the absolute value |
| rpm | int16, big-endian, revolutions per minute times 10 |
| rev/s | int16, big-endian, revolutions per second times 100 |

No chip is flags `0x00` and zeros. A sample older than 250 ms clears bit1 and bit3. Bit3 is set only for an image column stream (image mode, or a sequence item that is an image) while sync is on and the absolute rate is at least the minimum. Patterns, live frames, and the retro strobe do not set it, and the strobe path does not read the gyro.

`0x15` returns the live settings. The column pitch in the reply is the value timing uses: the radius-derived pitch when auto is on, otherwise the stored manual pitch.

```
0xFF  0xB2  enabled  auto  radius  centi_hi  centi_lo  min_hi  min_lo  axis  0xFE
```

`enabled` and `auto` are 0 or 1. `radius` is centimeters. Column pitch is uint16 centidegrees, big-endian (66 means 0.66 degrees). The minimum rate is uint16 deg/s, big-endian. A payload byte may be `0xFE` (2.54 degrees, or 254 deg/s). That byte is inside the length-sized frame, same as every other command. The ESP32 reads the 8-byte `0xB2` and `0xBF` reports by count, then checks the trailer.

The Teensy rejects `0x16` unless the radius is 10–150 cm, the column pitch is 20–1000 centidegrees (0.2–10 degrees), and the minimum rate is 30–1500 deg/s. Auto pitch still stores the manual pitch, and timing ignores it until auto is off. A rejected set does not change EEPROM. The store is address 32, magic `0xC6`, version 2. A magic `0xC5` record (the old degrees-per-image layout) is ignored and the compile-time defaults load. The axis byte is read-only.

Column time, while tracking, is `degreesPerColumn / abs(deg/s)` seconds. Image width is not in that formula. The column index wraps at the bitmap width, so the picture tiles. LED pitch is the compile-time constant `GYRO_LED_PITCH_MM` (1000/144 mm). Auto pitch is `(pitch_mm / (radius_cm × 10)) × (180 / π)` degrees.

Most commands get a short ack from the Teensy: `0xFF 0xAA CMD 0xFE`. A rejected battery or spin set is `0xFF 0xAB CMD 0xFE`. Status, battery, and SD list replies use their own framed packets (`0xBB`, `0xBE`, `0xCC`, and others). Live frames (`0x05`) have no ack.

The ESP32 owns `Serial2` through one mutex-guarded writer (`firmware/esp32_firmware/src/teensy_uart.cpp`). HTTP handlers, BLE, ESP-NOW apply paths, and the status poll take that writer for the whole request/response exchange, so two frames cannot interleave. BLE callbacks queue a frame and the Arduino loop sends one command, then forwards the Teensy reply as `0xD0 … 0xD1` ([BLE_PROTOCOL.md](BLE_PROTOCOL.md)). That forward accepts only the ack or reject for the command just sent, or that command's data marker. A self-test keeps the writer until the finished `0xB4` report. After an ack timeout the writer waits 150 ms and discards a late matching `0xAA` or `0xAB`, so a retry cannot treat that late ack as its own success.

Command routes wait for that ack, or for the matching framed reply, before they answer HTTP. A missing ack is **504**. A busy UART is **503**. `POST /api/live` is the high-rate exception: the Teensy does not ack `0x05`, so the route returns after the UART write. When you add a command, follow this framing. Do not add a parallel text protocol.

## WiFi and HTTP

The ESP32-S3 is AP+STA.

| | |
|---|---|
| AP SSID | `POV-POI-WiFi` |
| AP password | `povpoi123` |
| AP address | `http://192.168.4.1` |
| mDNS | `http://povpoi-<id>.local` printed at boot. Not `povpoi.local`. |

HTTP is the API both UIs use. The endpoint list in the firmware is the authority; [API.md](API.md) is the written version of every route `setupWebServer()` registers. There is no authentication, and `server.enableCORS(true)` leaves CORS open. Command handlers that wait for a Teensy ack answer `"status": "ok"` only after that ack. `POST /api/live` answers after the UART write because live frames have no ack. Common routes:

| Method | Path | Role |
|---|---|---|
| GET | `/` | Embedded page, or SPIFFS `index.html` if present |
| GET | `/api/status` | Status |
| GET | `/api/battery` | Latest INA219 reading from UART `0x11` |
| GET/POST | `/api/battery/config` | Pack limits. GET is UART `0x12`. POST is UART `0x13` |
| GET | `/api/spin` | Latest GY-521 rate from UART `0x14` |
| GET/POST | `/api/spin/config` | Speed sync. GET is UART `0x15`. POST is UART `0x16` |
| POST | `/api/mode` | Display mode |
| POST | `/api/brightness` | Brightness |
| POST | `/api/framerate` | Frame rate |
| POST | `/api/pattern` | Pattern |
| POST | `/api/image` | Image upload |
| POST | `/api/live` | Live frame |
| GET/POST | `/api/hardware/leds` | Physical count and sacrificial count |

`GET /api/battery` asks the Teensy for command `0x11` and returns JSON (`present`, `pack`, `voltage`, `current`, `power`, `percent`, `runtimeMinutes`, `low`, `critical`, `cutoffPending`, `cutoffLatched`, `shuntOhms`, `buckEnPin`). `GET /api/battery/config` returns the stored warn, critical, and cutoff voltages, `cutoffEnabled`, and `capacityMah`. `POST /api/battery/config` writes them. The shunt stays 0.1 Ω in firmware. The cutoff can switch the buck off.

`GET /api/spin` asks for command `0x14` and returns `present`, `sample`, `syncEnabled`, `tracking`, `axis`, `axisIndex`, `degPerSec`, `rpm`, `revPerSec`, and `fullScaleDps`. `GET` and `POST /api/spin/config` carry `syncEnabled`, `autoPitch`, `radiusCm`, `degreesPerColumn`, and `minRateDegPerSec`. The axis and the LED pitch stay compile-time constants.

`POST /api/selftest` sends `0x17` and waits for a finished `0xB4` report. `GET /api/selftest` returns the last one. The walk brightness is 16. The run does not drive Teensy pin 2.

## BLE

The ESP32 BLE bridge speaks Nordic UART Service and translates those packets into the `0xFF … 0xFE` frames above. It does not send UTF-8 command lines. `CC_SET_PATTERN` (`0x04`) becomes UART `0x03` with a 9-byte slot-first body: an 8-byte type-first BLE payload gets slot 0 inserted. `CC_SET_PATTERN_ALL` (`0x06`) becomes UART `0x01` mode 2 index `0xFF`, which auto-cycles active pattern slots. Details: [BLE_PROTOCOL.md](BLE_PROTOCOL.md).

## Multi-poi

Live pairing is ESP-NOW (`firmware/esp32_firmware/src/espnow_sync.h`), not the HTTP routes. Saved peers, the group key, and the last show live in ESP32 Preferences (`poi_sync`). A new peer is accepted only during a 30 s pairing window on both poi. The window closes when those 30 s are up and stays closed across the `millis()` wrap. That window is the only time the group key is sent. Later messages except the pair exchange carry a counter and an 8-byte HMAC-SHA256 over the sender MAC, the destination MAC, and the frame. A receiver accepts that tag only for its own MAC or the broadcast address. A reboot skips 256 send counters. A pair frame does not change either counter. Dropping the last peer keeps the send counter when it generates a new group key, and keeps that MAC's receive counter. A missed unpair can restore the old key on the next pair. Dropping one peer while another stays paired keeps that MAC's receive counter across a reboot, in the same Preferences blob as the paired peers (version 4), so one write cannot save the peer list and drop the counter. Pairing that MAC again removes it from that list. A version 3 blob still loads. A version 2 blob is ignored. The lowest MAC is the leader. In mirror mode it broadcasts the show about once a second (`MSG_HEARTBEAT` version 2: mode, index, pattern, brightness clamped to 199, frame rate, `stateSeq`) and is the only poi that sends `MSG_SYNC_TIME` (`0x30`). The follower writes UART `0x08`. In mirror mode an HTTP image or sequence upload is also unicast as `MSG_CONTENT_BEGIN` (`0x50`), `MSG_CONTENT_CHUNK` (`0x51`, at most 230 data bytes), and `MSG_CONTENT_ACK` (`0x52`). Chunks are taken only from the begin sender. A received copy is cached and is not sent back. The leader is the only poi that catch-up sends a cached image or sequence. The receiver writes that image or sequence through `g_teensyUart` and waits for the Teensy ack. A mirrored sequence is applied only when its slot, item count, length, and pattern indexes match the HTTP sequence rules. Independent mode applies a `MSG_SET_*` only when that packet is a unicast; a broadcast `MSG_SET_*` is ignored. `POST /api/multipoi/peercmd` is that unicast. The legacy mDNS service `_povpoi._tcp` (`MDNS.addService("povpoi", "tcp", 80)`) still feeds `GET /api/sync/status`, `POST /api/sync/discover`, and `GET /api/sync/data`. `POST /api/sync/push` and `POST /api/sync/execute` are removed. Behavior on real hardware is unproven. See [POI_PAIRING.md](POI_PAIRING.md).
