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

- `0xFF` starts a frame. `0xFE` ends it. The parser accepts the end marker once at least 4 bytes are in the buffer.
- For every command except image upload (`0x02`), `LEN` is one byte and is the payload length.
- For `0x02`, the two bytes after the command are a 16-bit length (high byte first). The image header then carries width and height as little-endian uint16.

Image upload layout, from `receiveImage()`:

```
0xFF  0x02  len_hi  len_lo  width_lo  width_hi  height_lo  height_hi  RGB…  0xFE
```

### Commands the Teensy handles

| CMD | Meaning | Payload |
|---|---|---|
| `0x01` | Set mode | mode, index |
| `0x02` | Upload image | 16-bit length, then width, height, RGB |
| `0x03` | Upload pattern | pattern body |
| `0x04` | Upload sequence | sequence body |
| `0x05` | Live frame | RGB for the current display height |
| `0x06` | Brightness | 0–255 |
| `0x07` | Frame rate | uint16 FPS, big-endian. A 1-byte payload is a legacy delay in milliseconds. |
| `0x08` | Sync time offset | int32 milliseconds, big-endian |
| `0x09` | LED config | physical LED count, sacrificial count |
| `0x0A` | Read LED config | none. Reply is `0xFF 0xBD num sacrificial display 0xFE` |
| `0x0B` | Next image slot | slot index. The Teensy accepts `0 .. MAX_IMAGES-1` (0–199 on the PSRAM build) and resets the slot to 0 after the next `0x02`. The ESP32 only sends 0–127. Sequence items store an image index in 7 bits, so slots 128–199 cannot be played from a sequence. |
| `0x10` | Status | none |
| `0x11` | Battery | none. Reply is `0xFF 0xBE` then 8 bytes then `0xFE` |
| `0x12` | Battery limits | none. Reply is `0xFF 0xB1` then 9 bytes then `0xFE` |
| `0x13` | Set battery limits | 9 bytes: warn, critical, and cutoff as uint16 centivolts big-endian, then cutoff enabled (0 or 1), then capacity mAh uint16 big-endian. Ack `0xAA` on success, `0xFF 0xAB 0x13 0xFE` on reject |
| `0x14` | Spin rate | none. Reply is `0xFF 0xBF` then 8 bytes then `0xFE` |
| `0x15` | Spin settings | none. Reply is `0xFF 0xB2` then 8 bytes then `0xFE` |
| `0x16` | Set spin settings | 7 bytes: sync enabled (0 or 1), auto pitch (0 or 1), radius cm, column pitch uint16 centidegrees big-endian, minimum rate in deg/s uint16 big-endian. Ack `0xAA` on success, `0xFF 0xAB 0x16 0xFE` on reject |
| `0x20` | Save image to SD | filename length, filename, image slot |
| `0x21` | List SD images | none |
| `0x22` | Delete SD image | filename |
| `0x23` | SD card info | none |
| `0x24` | Load SD image into a slot | filename, slot |
| `0x30` | Pattern preset | subcommand, then a name for save, load, and delete |

`0x20`–`0x30` are compiled in because `SD_SUPPORT` is defined. SD paths are `/poi_images/*.pov` and `/poi_patterns/*.pat`.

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

When the debounce expires the Teensy sends one unsolicited `0xFF 0xBC 0x01 0xFE`, flushes the UART, then drives pin 2 low. The ESP32 drains an unexpected `0xBC` while waiting for another reply so the next `0xBE` stays aligned. Both boards lose 5 V when EN falls, so the useful notice is bit4 during the debounce.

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

`enabled` and `auto` are 0 or 1. `radius` is centimeters. Column pitch is uint16 centidegrees, big-endian (66 means 0.66 degrees). The minimum rate is uint16 deg/s, big-endian. A payload byte may be `0xFE` (2.54 degrees, or 254 deg/s). The Teensy sizes a `0x16` frame from the length byte and treats `0xFE` as the trailer only after those payload bytes. The ESP32 does the same when it reads the 8-byte `0xB2` and `0xBF` reports.

The Teensy rejects `0x16` unless the radius is 10–150 cm, the column pitch is 20–1000 centidegrees (0.2–10 degrees), and the minimum rate is 30–1500 deg/s. Auto pitch still stores the manual pitch, and timing ignores it until auto is off. A rejected set does not change EEPROM. The store is address 32, magic `0xC6`, version 2. A magic `0xC5` record (the old degrees-per-image layout) is ignored and the compile-time defaults load. The axis byte is read-only.

Column time, while tracking, is `degreesPerColumn / abs(deg/s)` seconds. Image width is not in that formula. The column index wraps at the bitmap width, so the picture tiles. LED pitch is the compile-time constant `GYRO_LED_PITCH_MM` (1000/144 mm). Auto pitch is `(pitch_mm / (radius_cm × 10)) × (180 / π)` degrees.

Most commands get a short ack from the Teensy. Status, battery, and SD list replies use their own framed packets (`0xBB`, `0xBE`, `0xCC`, and others). When you add a command, follow this framing. Do not add a parallel text protocol.

## WiFi and HTTP

The ESP32-S3 is AP+STA.

| | |
|---|---|
| AP SSID | `POV-POI-WiFi` |
| AP password | `povpoi123` |
| AP address | `http://192.168.4.1` |
| mDNS | `http://povpoi-<id>.local` printed at boot. Not `povpoi.local`. |

HTTP is the API both UIs use. The endpoint list in the firmware is the authority; [API.md](API.md) is the written version of every route `setupWebServer()` registers. There is no authentication, and `server.enableCORS(true)` leaves CORS open. Handlers that accept a command answer `"status": "ok"` without a Teensy confirmation. Common routes:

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

## BLE

The ESP32 BLE bridge speaks Nordic UART Service and translates those packets into the `0xFF … 0xFE` frames above. It does not send UTF-8 command lines. Details: [BLE_PROTOCOL.md](BLE_PROTOCOL.md).

## Multi-poi

Live pairing is ESP-NOW (`firmware/esp32_firmware/src/espnow_sync.h`), not the HTTP routes. Peers are RAM-only. Mirror mode forwards mode, pattern parameters, brightness, frame rate, and a time offset. It does not copy images. The legacy mDNS service `_povpoi._tcp` (`MDNS.addService("povpoi", "tcp", 80)`) feeds `/api/sync/*`. `POST /api/sync/push` acknowledges the body and does not apply it. Behavior on real hardware is unproven. See [POI_PAIRING.md](POI_PAIRING.md).
