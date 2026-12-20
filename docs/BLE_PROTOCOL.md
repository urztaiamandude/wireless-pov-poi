# BLE protocol

The ESP32 bridge is `firmware/esp32_firmware/src/ble_bridge.cpp`. It advertises one service, the Nordic UART Service, and translates `0xD0 … 0xD1` writes into the Teensy frame `0xFF CMD LEN DATA 0xFE`. It does not parse text commands.

BLE is compiled when `BLE_ENABLED` is set. The bridge is constructed from `esp32_firmware.ino` and polled from `loop()`.

## GATT

| | UUID | Properties |
|---|---|---|
| Service | `6e400001-b5a3-f393-e0a9-e50e24dcca9e` | Nordic UART Service |
| RX (phone → poi) | `6e400002-b5a3-f393-e0a9-e50e24dcca9e` | write, write without response |
| TX (poi → phone) | `6e400003-b5a3-f393-e0a9-e50e24dcca9e` | read, notify, plus a CCCD (`BLE2902`) |

The GAP name is `Wireless POV Poi`. Advertising includes the service UUID and scan response. Preferred connection intervals are `0x06` and `0x12`. The sketch does not call `setMTU`. Notify chunks are capped at `BLE_MAX_PACKET_SIZE` (509) with 10 ms between chunks.

The bridge keeps one `deviceConnected` flag. After a disconnect it waits 500 ms and calls `startAdvertising()` again. It does not configure a connection limit in the controller.

## Frame

App → device:

```
0xD0  opcode  payload…  0xD1
```

The bridge strips `0xD0` and `0xD1`. `opcode` is the first byte it keeps. The rest is the payload.

Device → app, built from a Teensy frame `0xFF cmd len data… 0xFE`:

```
0xD0  cmd  data…  0xD1
```

The length byte is dropped. A Teensy ack is `0xFF 0xAA <cmd> 0xFE` (four bytes, no extra data). The bridge treats `0xAA` as the command and the following command byte as the length, so the notify is:

```
0xD0 0xAA 0xD1
```

`CC_SUCCESS` (`0x00`) and `CC_ERROR` (`0x01`) are constants in the header. The bridge never sends them. A client that waits for `D0 00 D1` will not see a success.

The BLE callback queues the Teensy frame. The Arduino loop sends one queued command, waits for the Teensy reply that belongs to that command, and forwards that reply in the notify format above. An ack must carry the same command byte. A status, battery, list, or self-test reply must carry that command's marker. A late reply from an earlier command is skipped. Status, battery, list, and reject frames are forwarded the same way. A list reply may be longer than the 1024-byte command buffer; the bridge reads up to the 4100-byte UART reply cap. A live frame (`0x05`) has no Teensy reply, so the bridge sends no notify. Self-test (`0x17`) keeps the UART session until the finished `0xB4` report, or until the 8 second timeout. If the queue is full, or the Teensy does not answer, the notify is `0xD0 0xAB 0xD1`. A queue-full reject is sent after the replies for commands that were already queued.

## Opcodes the bridge handles

| Opcode | Name | What the bridge sends to the Teensy |
|---|---|---|
| `0x02` | `CC_SET_BRIGHTNESS` | `0xFF 0x06 0x01 <brightness> 0xFE` |
| `0x03` | `CC_SET_SPEED` | `0xFF 0x07 <len> <payload> 0xFE`. One payload byte is the legacy delay in milliseconds, not the 16-bit FPS the web API sends. |
| `0x04` | `CC_SET_PATTERN` | Opcode rewritten to `0x03`. An 8-byte type-first body gets slot `0` inserted. A 9-byte slot-first body is forwarded as-is. Other lengths are dropped. See below. |
| `0x05` | `CC_SET_PATTERN_SLOT` | `0xFF 0x01 0x02 0x02 <slot> 0xFE` (mode 2, that index). The slot byte is not range-checked. |
| `0x06` | `CC_SET_PATTERN_ALL` | `0xFF 0x01 0x02 0x02 0xFF 0xFE`. Mode 2 with index `0xFF` auto-cycles active pattern slots on the Teensy. |
| `0x0E` | `CC_SET_SEQUENCER` | Opcode rewritten to `0x04`. Payload copied unchanged. |
| `0x0F` | `CC_START_SEQUENCER` | `0xFF 0x01 0x02 0x03 <index> 0xFE` (mode 3, that sequence index). |
| anything else | pass-through | `0xFF <same opcode> <len> <payload> 0xFE`. The Teensy has no handler for `0x00` or `0x01`. |

### `0x02` brightness

```
D0 02 80 D1
```

sets brightness 128. The byte is forwarded as-is.

### `0x03` speed

```
D0 03 14 D1
```

is a one-byte frame delay of 20 ms on the Teensy (`0x07` with length 1). It is not "50 FPS". The web route `POST /api/framerate` uses a different, two-byte FPS encoding. Sending two payload bytes here would forward both, and the Teensy would read them as big-endian FPS.

### `0x05` show a pattern slot

```
D0 05 03 D1
```

shows pattern slot 3, if that slot is active. Slots are 0–18. The old "1–15" range is wrong. This command does not upload pattern data.

### `0x0F` start a sequence

```
D0 0F 01 D1
```

selects sequence mode and sequence index 1. It does not upload the sequence.

### `0x0E` sequence upload

The bridge does not reshape the payload. The Teensy `receiveSequence()` reads:

```
seqIndex  count  loop  (item  duration_hi  duration_lo) × count
```

`seqIndex` must be 0–4 or the Teensy returns without storing. `count` must be 1–10. A short payload or a pattern index above 18 is dropped. Playback walks at most 10 items. `loop` is 0 or 1. Each `item` byte uses bit 7 as the kind flag: 0 = image index 0–127, 1 = pattern index 0–18. A valid upload replaces `/poi_sequences/default.seq` when the SD card is present.

A payload that starts at `count` and omits `seqIndex` and `loop` is stored shifted. That layout is not implemented as a translator.

### `0x04` set pattern

The Teensy stores nine data bytes (`receivePattern()`):

```
slot  type  r1  g1  b1  r2  g2  b2  speed
```

`slot` must be 0–18. `type` is the pattern id, also 0–18.

The bridge accepts two BLE bodies and always forwards the nine-byte Teensy form as `0xFF 0x03 0x09 … 0xFE`:

1. Eight bytes, type first: `type, r1, g1, b1, r2, g2, b2, speed`. Slot `0` is inserted. This is the layout this page used to specify.
2. Nine bytes, slot first: `slot, type, r1, g1, b1, r2, g2, b2, speed`. Same layout as `POST /api/pattern`.

A type or slot outside 0–18, or any other length, is dropped and nothing is written to the UART.

Eight-byte rainbow, speed 50:

```
D0 04  00  FF 00 00  00 00 FF  32  D1
```

The Teensy receives slot 0, type 0, color1 red, color2 blue, speed 50.

Nine-byte form of the same pattern:

```
D0 04  00 00  FF 00 00  00 00 FF  32  D1
```

### `0x06` auto-cycle patterns

```
D0 06 D1
```

The bridge sends mode 2, index `0xFF`. The Teensy keeps `currentIndex` at `0xFF` and walks every **active** pattern slot in order, 4 seconds each, then wraps. Inactive slots are skipped. The live slot is `syncedMillis / 4000` modulo the active-slot count. UART `0x08` carries the ESP32 synced millisecond clock, and the Teensy latches that value against its own `millis()`, so paired poi with the same active slots stay together after a join or a Teensy reboot once the next `0x08` arrives. Status and the show heartbeat keep index 255 while auto-cycle is running. A second `0x06` while already cycling does not leave auto-cycle. Selecting a single slot with `CC_SET_PATTERN_SLOT` leaves auto-cycle.

## What is not on BLE

- Image upload. There is no image opcode.
- LED count. Use `POST /api/hardware/leds`.
- A generated success or error frame. Watch for `D0 AA D1` if you need the Teensy ack, and treat it as "an ack was forwarded," not as a decoded command number.

## Notifying the phone

TX supports read and notify. The bridge writes a value and calls `notify()` from `sendResponse()`. Enable notifications on the TX characteristic after connect.

## Sketch of a client

UUIDs and the brightness write match the bridge. The notify check has to look for `0xAA`, not `0x00`.

```dart
final serviceUuid = Guid("6e400001-b5a3-f393-e0a9-e50e24dcca9e");
final rxUuid = Guid("6e400002-b5a3-f393-e0a9-e50e24dcca9e");
final txUuid = Guid("6e400003-b5a3-f393-e0a9-e50e24dcca9e");

Future<void> setBrightness(BluetoothCharacteristic rx, int brightness) async {
  await rx.write([0xD0, 0x02, brightness & 0xFF, 0xD1]);
}

void onNotify(List<int> value) {
  // Teensy ack arrives as D0 AA D1. 0x00 is not produced by this firmware.
  if (value.length >= 3 && value[0] == 0xD0 && value[1] == 0xAA) {
    // ack forwarded; the original command byte is not in this packet
  }
}
```

A type-first pattern write (slot 0 is inserted by the bridge):

```dart
await rx.write([
  0xD0, 0x04,
  0x00,       // type (rainbow)
  0xFF, 0x00, 0x00,
  0x00, 0x00, 0xFF,
  0x32,       // speed
  0xD1,
]);
```

The nine-byte slot-first form is also accepted:

```dart
await rx.write([
  0xD0, 0x04,
  0x00,       // slot
  0x00,       // type (rainbow)
  0xFF, 0x00, 0x00,
  0x00, 0x00, 0xFF,
  0x32,       // speed
  0xD1,
]);
```

Auto-cycle:

```dart
await rx.write([0xD0, 0x06, 0xD1]);
```

## Known gaps

- Success and error opcodes `0x00` and `0x01` are not emitted. Acks are `0xAA` with the command byte dropped.
- `CC_SET_SPEED` is a millisecond delay when the payload is one byte. It is not the web API's frames-per-second field.
- `CC_SET_SEQUENCER` is a raw copy. The Teensy layout is `seqIndex, count, loop, items…`.
- No image transfer, no MTU request, and no second GATT service.
