# POV Poi — Bug Log & Solutions

Entries are reverse-chronological. Search this file before debugging any recurring issue.

---

### 2026-12-29 — BUG-033: Paired storage could delete a restored rename, report a false match, or undo a delete

**Issue**: A failed rename put the image back under its original name, but the saved tombstone stayed, so the next scan deleted the restored file. A failed copy could be reported as synced after tombstone clearing. Deleting a name that had no manifest record stored CRC 0, and that tombstone deleted a later file with the same name. An interrupted delete removed the live file before its backup, and recovery restored the leftover backup.

**Root Cause**: Rename rollback reloaded the manifest and left the tombstone. Clear step promoted failed to queued, and an idle queue is reported synced. A tombstone CRC of 0 matched any file. Delete removed the live file first, which is the same missing-file-plus-backup state as an interrupted commit.

**Solution**: Rename rollback restores the records from before the rename. A failed copy stays failed. A delete stats the file and stores that CRC, and CRC 0 does not hold a later file. Delete removes the backup before the live file.

**Prevention**: Do not leave a tombstone on a name that a rollback restored. Do not report synced after a failed copy. Do not treat an unread CRC as a match. Remove the backup before the live file.

---

### 2026-12-29 — BUG-032: Paired storage could undo a delete or stall on one bad file

**Issue**: Backup recovery restored a leftover `.bak` after a delete. One invalid or zero-byte file, or an image name that still included `.pov`, failed the whole card scan. Tombstone clearing reused a stale peer manifest, an ignored tombstone revision was not saved, and a failed storage state blocked clearing. `POST /api/sd/delete` reported success when the Teensy acked a failed removal. A delete or upload could change the card and then lose the manifest save.

**Root Cause**: Recovery treated every missing file as an interrupted commit. Scan treated one bad listing as a card failure. Delete acked even when `SD.remove` failed. The tombstone was written after the card change.

**Solution**: Delete removes the file and its backup, and acks only when both are gone. Scan skips a bad name or empty file and strips `.pov` before the 31-character check. A tombstone is saved before the file is removed and keeps the deleted CRC, so the same bytes stay deleted across a failed save or power loss. Tombstone clearing asks for a fresh peer manifest, saves an ignored revision, and resumes after a successful scan.

**Prevention**: Do not restore a backup after a finished delete. Do not report a delete that did not remove the file.

---

### 2026-12-29 — BUG-031: Rename could change one card without a sync record

**Issue**: `storageRenameLocal` renamed the image and rewrote bank references before it loaded the manifest. If that load failed, the card had already changed, the rename was not recorded, and the peer was not told. Upload, delete, bank, pattern, and sequence writes had the same order: the card changed, then sync tried to record it.

**Root Cause**: The manifest check ran after the card mutation.

**Solution**: Each of those paths loads the manifest and checks that the change can be recorded before the card is changed. A rename that cannot be recorded afterward is reversed. Failure recovery copies the pairing leader onto the follower when revision cannot settle the cards, unless the leader card is blank or unreadable.

**Prevention**: Do not change paired storage until the manifest can record that change.

---

### 2026-12-29 — BUG-030: Paired storage could wipe history or report a false match

**Issue**: A failed manifest read was treated as an empty table and the next save wrote that empty table over `/poi_sync/manifest.bin`. UART `0x25` commit deleted the current file before renaming the replacement. Reconcile deleted banks without reloading RAM. A live announce marked storage synced before the file arrived. The manifest held 160 records. A failed card listing still finished the scan. A sequence or image show-copy timeout marked storage failed. A synced bank file could exceed the 24000-byte loader. A 32-character pattern name was saved locally and skipped by paired sync.

**Root Cause**: Read failure, a missing file, and a corrupt manifest shared one empty-table path. Commit removed the destination first. Several success paths ignored the file, the listing, or the record table.

**Solution**: A failed or corrupt manifest read keeps the previous history and reports failure. Commit moves the current file to `.bak` and restores it if the install fails. Reconcile reloads banks after a bank delete. An announce stays queued until the file CRC matches. The manifest holds 255 records. A failed listing does not finish the scan. Only a storage file timeout marks storage failed. Bank writes stay within 24000 bytes. Pattern names are 1–31 characters, and a name that cannot be synced is rejected.

**Prevention**: Do not treat a failed read as an empty store. Do not delete the current file before the replacement is in place. Do not report `synced` until the file is present.

---

### 2026-12-29 — BUG-029: Mirrored upload stored the follower image by slot

**Issue**: A mirrored image upload sent the slot, not the stem. The follower wrote `slotN` and later showed a different catalog entry. Duration fields also committed every keystroke, stored 250 ms for an empty field, and could store NaN.

**Root Cause**: Content begin had no stem, and the follower apply path skipped `0x0C` and `0x24`. Duration inputs wrote on every change.

**Solution**: Content begin carries the stem. The follower stores with `0x0C` and `0x02` and, in mirror mode, loads by stem. Duration inputs commit on blur or Enter and restore the previous value when the field is empty or invalid.

**Prevention**: Paired storage is keyed by stem. Host tests require an image begin to carry that stem.

---

### 2026-12-29 — BUG-028: Rejected bank-file begin left an oversized write length

**Issue**: UART `0x19` write-begin stored the requested length, then rejected values above 24000. A later chunk could `memcpy` past the 24000-byte bank write buffer.

**Root Cause**: The size check ran after `g_bankWriteLen` was assigned, and write-chunk trusted that stored length.

**Solution**: Reject the length before storing it, clear the write length on reject, and require every chunk to fit both the accepted length and `kBankFileMaxBytes`.

**Prevention**: Bound a buffer write from the buffer size, not from a length that a rejected command left behind.

---

### 2026-12-29 — BUG-027: Bank save, default-show catalog, and silent upload

**Issue**: A failed bank save or delete left the ESP32 RAM copy changed. After a catalog refresh the default show could pick the picture already on the strip. Standard banks honored a per-entry `durationMs`. UART `0x02` stopped the default show before the frame was accepted, and a `show=0` upload replaced the picture on the strip.

**Root Cause**: Save and delete mutated `g_banksDoc` before the SD write. The default show reused a stale catalog index. `bankHoldMs` treated any integer `durationMs` as an override. Upload wrote `g_sdPlay` and called `stopDefaultShow()` up front.

**Solution**: Restore the RAM bank document when the SD write fails, and stop playback only after a successful delete. Re-find the current default-show image by stem after the catalog refresh. `0x02` stores into the preload buffer and SD; `show=0` leaves the display alone, and a shown upload is loaded by stem with `0x24`. A later owner direction replaced the standard/show split: every bank keeps a default duration, and an entry uses `durationMs` only when that override is set.

**Prevention**: Mutate bank RAM only after a successful card write, or restore it. Identify the showing default-show image by stem, not by catalog index. Keep an entry without `durationMs` on the bank default. Treat `0x02` as a store.

---

### 2026-12-29 — BUG-026: Bank review issues from the SPIFFS playlist design

**Issue**: PR #239 review found starter preload form order, starter slots overlapping user slots, generated-entry mirroring that overwrote follower pattern slot 18, `/api/pattern` leaving a generated bank entry on screen, `/api/sd/load` not stopping playback, display handlers cancelling playback before validation, a non-atomic `/banks.json` save, and Banks editor autosave races.

**Root Cause**: Banks lived in ESP32 SPIFFS, image entries were RAM slots, and several handlers stopped the clock before checking the request.

**Solution**: Images persist on the Teensy SD card and banks name file stems. Generated follower cues use ESP-NOW `MSG_BANK_CUE` (`0x14`). Pattern, mode, sequence, live, and SD load clear bank state after the request is valid. Bank saves write a temp file and recover from tmp/bak. The Banks editor flushes autosave before leaving or reloading.

**Prevention**: Validate a display request before cancelling bank playback. Keep bank files on the Teensy card and write them atomically.

---

### 2026-12-20 — BUG-025: Wi-Fi AP failed with ESP_ERR_NO_MEM after BLE started

**Issue**: On an ESP32-S3 N16R8, firmware built from `main` (`e3bf7b2`) used 81.5% static RAM (267020 of 327680 bytes). BLE initialized, then `esp_wifi_init` returned 257 (`ESP_ERR_NO_MEM`) with `Expected to init 4 rx buffer, actual is 1`. The AP stayed at `0.0.0.0` and `POV-POI-WiFi` never appeared. The same board booted Wi-Fi AP, BLE, and ESP-NOW together at `facd33b`, before PRs #231–#234.

**Root Cause**: Those PRs added static internal DRAM buffers: `handleUploadImage` `imageBuffer` (76,800 bytes) and `scaledImage` (38,400), `ESPNowSync` `_txImage` and `_rxImage` (38,400 each, inside the 78,780-byte `espNowSync` object), `g_teensyUart.frameBuf_` (4,100), and the heap `BLEBridge` UART queue and reply buffers. PlatformIO counts the static arrays in the 81.5% figure. After BLE claimed its share of the remaining internal heap, Wi-Fi could not allocate its RX buffers.

**Solution**: `allocPreferPsram()` in `src/psram_buf.h` places those staging buffers in PSRAM and falls back to internal DRAM only if PSRAM is missing. Boot order stays BLE, then Wi-Fi AP+STA, then ESP-NOW. Startup logs print free internal heap, the largest internal block, and free PSRAM. Mirror chunking, CRC-32, bitmap ACK, the UART mutex, BLE notify framing, and `MAX_BRIGHTNESS` 199 are unchanged.

**Prevention**: Keep image-sized ESP32 buffers out of static DRAM. After an ESP32 firmware change, check `pio run -e esp32s3` RAM use and the `[MEM]` boot lines. ADR-009 already requires PSRAM for large ESP32 buffers.

---

### 2026-12-20 — BUG-024: Vite production build emitted ES modules that SPIFFS cannot serve

**Issue**: `npm run build` in `firmware/esp32_firmware/webui/` wrote `dist/index.html` with `<script type="module" crossorigin src="/assets/index-*.js">` and split Capacitor `web-*.js` chunks that start with `import` / `export`. With that `dist/` present, `pio run -e esp32s3` and `python3 check_forbidden_patterns.py` failed on `[es-module-script-tag]` and `[es-module-bare-import]`.

**Root Cause**: Vite's default app build is an ES module graph. Capacitor web plugins load through dynamic `import()`, so Rollup split those files. The HTML plugin always tags the entry script as `type="module"`. The SPIFFS checker rejects both.

**Solution**: The production build uses `format: 'iife'` and `inlineDynamicImports: true`, relative `base: './'`, and a small HTML plugin that rewrites the entry tag to a classic `<script defer src="...">`. Vite dev is unchanged. `MAX_BRIGHTNESS` stays 199.

**Prevention**: After `npm run build`, run `python3 check_forbidden_patterns.py` with `webui/dist` present. Do not bypass the ES-module rules with `FORBIDDEN_OK`.

---

### 2026-12-20 — BUG-023: Mirror content echoed, stalled the next copy, and accepted a bad sequence

**Issue**: A poi that received a mirrored image or sequence cached it and sent it back to every peer, including the sender, so the copy bounced and kept rewriting the Teensy. While that receive buffer stayed held for UART or for a cache copy waiting on an in-flight send, the next begin was rejected, and a send longer than the begin retries dropped the following copy. `applySequenceToTeensy()` forwarded a reassembled body after only a length check, so a count above 10 could make the Teensy read past the 10-item arrays.

**Root Cause**: `commitContentCache()` set `_txNeedImage` and `_txNeedSeq` on every receiver. The UART hold reused the reassembly buffer. The receive path did not apply the HTTP sequence checks.

**Solution**: A received copy is cached and not sent back. The receive buffer stays held until UART and the cache copy finish, and begin retries last 16 seconds so a following copy is not dropped during that hold. Sequence bodies are applied only when the slot is 1–4, the count is 1–10 and matches the length, loop is 0 or 1, and each pattern index is 0–18.

**Prevention**: Do not rebroadcast a received mirror copy. Keep the receive buffer until UART finishes. Reject a sequence the HTTP upload would reject. `test_sync_logic` covers the no-echo rule, the held-begin reject, the retry budget, and the sequence body checks.

---

### 2026-12-20 — BUG-022: Mirror content copy could tear a UART write or mix two senders

**Issue**: After a mirrored image finished reassembly, the receive buffer was released before the UART write finished, so a new begin could overwrite the bytes still going to the Teensy. Content ACKs updated send state from the radio callback while `loop()` was sending. Chunks were accepted from any paired peer with the same transfer id. A mirrored slot did not advance `nextImageSlot`. Entering mirror made every poi push its own cache. Unpairing during a send could skip the next peer. A receive that finished while this poi was sending left the old cache in place.

**Root Cause**: Content begin, chunk, and ACK ran in the ESP-NOW callback. `_imageReady` was cleared before `applyImageToTeensy()`. `_rxMac` was stored and never checked. Catch-up was armed on every poi that entered mirror.

**Solution**: Hold the receive buffer until the UART write and the cache copy finish. Apply ACKs on `loop()`. Accept chunks only from the begin sender. Advance the slot allocator after a mirrored store. Only the leader catch-up sends cached content. Unpair restarts the current content send. A newer receive updates the cache once the in-flight send is idle, then that cache is sent.

**Prevention**: Keep content TX state on `loop()`. Do not reuse `_rxImage` or `_rxSeq` while UART is reading them. `test_sync_logic` covers the begin decision, the chunk sender check, the slot advance, and leader-only catch-up.

---

### 2026-12-20 — BUG-021: Mirror skipped images, and legacy sync routes reported success without applying

**Issue**: Mirror mode copied mode, pattern, brightness, frame rate, and the clock, and left an uploaded image or sequence on the poi that received the HTTP request. `POST /api/sync/push` acknowledged a body it did not apply. `POST /api/sync/execute` answered `settingsUpdated: true` even when the peer was offline and nothing was sent. Independent mode applied every paired `MSG_SET_*`, including a broadcast.

**Root Cause**: The show heartbeat has no image bytes, and ESP-NOW frames stop at 250 bytes. The HTTP sync handlers were stubs. `MSG_SET_*` had no unicast check, so a broadcast could override a poi in independent mode. `peercmd` is the intentional unicast of those same messages.

**Solution**: Mirror unicasts the scaled RGB or the sequence body as `MSG_CONTENT_BEGIN` / `MSG_CONTENT_CHUNK` / `MSG_CONTENT_ACK`, 230 data bytes per chunk, with a CRC-32 check before the UART write. Independent mode applies `MSG_SET_*` only when the HMAC is tagged for this MAC. The two broken HTTP routes are removed. `test_sync_logic` covers chunk reassembly, the unicast filter, and the removed routes.

**Prevention**: Keep image copy on the ESP-NOW path. Do not restore an HTTP sync route that reports success without applying the body. Leave the two-poi hardware check open until it has been run.

---

### 2026-12-20 — BUG-020: UART frames could interleave, and a dropped byte desynced the next command

**Issue**: BLE callbacks and HTTP handlers could both write the ESP32 `Serial2` link, so two frames interleaved. Most HTTP routes answered `{"status":"ok"}` as soon as the bytes left the ESP32, even when the Teensy never acked. A dropped `0xFF`, payload byte, or trailer left the Teensy parser waiting on a length that no longer matched the next frame.

**Root Cause**: There was no single UART owner. Ack waits existed only on a few SD and config paths. Length-sized frames fixed a payload `0xFE`, but a missing byte still left a partial frame in `cmdBuffer` with no idle timeout.

**Solution**: `g_teensyUart` is the only ESP32 writer. BLE queues frames for the Arduino loop, which forwards the Teensy reply as `0xD0 AA D1` (or the matching status, battery, or list payload). The forwarded reply must be the ack, reject, or data marker for the command just sent. A full queue or a missing reply notifies `0xD0 AB D1`, and a queue-full reject waits until earlier queued replies have been sent. Self-test holds the UART session across every `0xB4` report. List replies use a 4100-byte buffer, matching the UART parser cap. Command routes wait for `0xAA` or return 504/503. After a timeout the writer discards a late matching ack for 150 ms. `POST /api/live` still returns after the write because `0x05` has no ack. `UartFrame.h` times out a partial frame after 50 ms and resyncs on the next `0xFF` after a bad length or trailer. The wire format is unchanged.

**Prevention**: Do not write `Serial2` except through `g_teensyUart`. Size every reply by its marker. Keep the BLE notify as `0xD0 AA D1`. `test_uart_frame` covers dropped start, payload, and trailer bytes, idle timeout, invalid length, ack matching, command-to-reply matching, a list reply longer than 1024 bytes, BLE notify translation, and late-ack discard.

---

### 2026-12-20 — BUG-019: Frame-rate delay overflow, unreachable PSRAM slots, RAM-only sequences, SD load into demo slot 0

**Issue**: `POST /api/framerate` stored any `uint16` and wrote `cachedFrameDelay` as `(uint8_t)(1000 / frameRate)`, which overflows below 10 FPS. The Teensy PSRAM array held 200 images while sequence items and the ESP32 API only address slots 0–127, so boot auto-load could fill slots 128–199 that nothing could play. Sequences lived only in RAM. `POST /api/sd/load` defaulted a missing `slot` to 0 and overwrote the demo image.

**Root Cause**: The HTTP route did not share the UI's 10–1000 FPS range. `MAX_IMAGES` was sized for PSRAM capacity rather than the 7-bit sequence index. `receiveSequence()` never wrote the SD card. The SD load handler treated a missing slot as 0.

**Solution**: Clamp FPS to 10–1000 on the ESP32 and the Teensy (`FrameRate.h`). Set `MAX_IMAGES` to 128 and stop auto-load at slot 127 (`ImageSlots.h`). Validate and persist sequences to `/poi_sequences/default.seq` (`SequenceStore.h`) and reload them on boot. A later save writes `/poi_sequences/default.tmp` first, because Teensy `FILE_WRITE` appends, and replaces `default.seq` only after that write is complete. Boot reload accepts only a file whose size is exactly one SEQ1 record. An omitted SD load slot uses the next user slot 5–127.

**Prevention**: Keep slot counts, sequence item encoding, and API bounds in the same headers the host tests compile. Do not default a load into a demo slot.

---

### 2026-12-20 — BUG-018: `CC_SET_PATTERN_ALL` blanked the strip

**Issue**: BLE `CC_SET_PATTERN_ALL` (`0x06`) sent UART mode 2 with index `0xFF`. `displayPattern()` treated any index `>= MAX_PATTERNS` as invalid and cleared the LEDs.

**Root Cause**: Auto-cycle was named in the BLE bridge and never implemented on the Teensy.

**Solution**: Mode 2 index `0xFF` walks active pattern slots every 4 seconds and wraps. The live slot comes from the synced millisecond clock so paired poi stay together. UART `0x08` carries the ESP32 synced clock and the Teensy latches it against its own `millis()`, so a Teensy reboot recovers on the next `0x08`. `currentIndex` stays `0xFF` so status still reports auto-cycle. Retro strobe uses the slot currently on the strip.

**Prevention**: `test_ble_pattern` covers the dwell, skipped inactive slots, wrap, the no-restart rule, and the clock latch across different Teensy uptimes.

---

### 2026-12-20 — BUG-017: BLE `CC_SET_PATTERN` stored a type-first body one field early

**Issue**: An 8-byte BLE pattern body `type, r1, g1, b1, r2, g2, b2, speed` was copied onto Teensy command `0x03`. `receivePattern()` reads `slot` first, so the type landed in `slot` and every later field shifted.

**Root Cause**: The bridge swapped opcode `0x04` to `0x03` and forwarded the payload unchanged. The Teensy layout is nine bytes and starts with `slot`.

**Solution**: `BlePatternTranslate.h` inserts slot 0 on an 8-byte type-first body and forwards a 9-byte slot-first body. Slot or type outside 0–18, and any other length, is dropped.

**Prevention**: `test_ble_pattern` checks both accepted layouts and the reject cases. `docs/BLE_PROTOCOL.md` lists both bodies.

---

### 2026-12-20 — BUG-016: Pattern Library opened on the wrong family and left Fire preview stuck

**Issue**: Pattern Library opened on the Images tab while A1 Nebula Spiral (Generated) was selected, so no thumbnail started highlighted. Preview fire stayed on after switching or stepping families, uploading a pattern, or Blackout. Shuffle could pick a pattern outside the visible Generated or Images grid. The spin preview stretched on viewports narrower than 280 px and did not redraw on resize. The disabled Live Stream slot claimed the firmware had no live-stream support.

**Root Cause**: Initial `family` was `images` and `selected` was `0`. Family changes, upload, and Blackout did not reset `previewMode`. Shuffle updated `selected` without the family tab. The canvas bitmap used `clientWidth` while CSS fixed height at 280 px, and the draw effect ran once. Live Stream wording ignored `POST /api/live`, Teensy mode 4, and Dashboard LiveDraw.

**Solution**: Open on Generated with A1 selected. Reset the preview to the selected pattern when switching or stepping families, uploading, or sending Blackout. Shuffle still spans Bank A and switches the tab to the picked pattern's family. The spin canvas keeps a square aspect ratio from the smaller of width and height and redraws on ResizeObserver, window resize, and orientation change. Live Stream stays disabled in Pattern Library, with wording that live frames already exist on the Dashboard.

**Prevention**: Keep the opening tab, selected pattern, and visible grid in agreement. Any action that leaves Fire preview must restore the pattern preview. Size a square canvas from both CSS axes and redraw when that size changes.

---

### 2026-12-17 — BUG-015: Paired poi clocks diverged, and a reboot dropped the pair

**Issue**: Both poi sent `MSG_SYNC_TIME` every 5 s and each adopted the other's clock, so the offset kept its size and flipped sign. Peers lived in RAM, so a reboot required pairing again. A missed mode or pattern command was never repeated.

**Root Cause**: There was no single clock sender. Pairing was not stored. Heartbeats carried status but the receiver did not apply them.

**Solution**: The lowest MAC is the only clock sender. The offset is `leaderMillis - localMillis + rtt/2`, and samples over 50 ms are dropped. Peers, sync mode, and the last show are stored in ESP32 Preferences. The leader broadcasts that show about once a second; a follower applies a newer sequence, including the first one after it boots. A new MAC is accepted only during a 30 s window on both poi. ADR-022.

**Prevention**: Do not let both poi write UART `0x08`. Keep `stateSeq` on the leader heartbeat so a dropped command still converges. `test_sync_logic` covers the leader test, the window, the sequence rule, the offset, and the 199 brightness cap.

---

### 2026-12-13 — BUG-014: Colour strobe repeated a flash colour at the tile wrap

**Issue**: `color_strobe_complementary_h0.png` and `color_strobe_triadic_h0.png` restarted on the same colour when the bitmap wrapped. Complementary alternation and the triadic cycle both broke at the seam.

**Root Cause**: `gen_color_strobe` numbered flashes from the start of a fixed 64-column tile. Duty 2 and gap 3 make a 5-column flash, and 64 columns hold 13 flashes. 13 mod 2 and 13 mod 3 are both 1, so the last flash used the same palette colour as the first.

**Solution**: The generator snaps the tile width to a whole number of palette cycles (flash period times palette length), nearest the requested width and at least one cycle. The default 2- and 3-colour images are 60×32 with 12 flashes. The complementary pair and the triadic triple are unchanged. Only those two PNGs were regenerated.

**Prevention**: `test_color_strobe_flash_count_is_multiple_of_palette` checks that the flash count divides the palette length and that the first and last flashes differ. `test_shipped_color_strobe_images_continue_palette_across_the_tile` checks the two PNGs in `pattern_images/`.

---

### 2026-12-13 — BUG-013: Uploaded images showed the top row on LED 0

**Issue**: A picture uploaded from the React app, the on-device page, or a sequence had its top row on LED 0 and its bottom row on LED 31. The ESP32 sequence builder also forced every image to the Width box (default 32) instead of that image's aspect ratio. Python converters defaulted to 31 rows and, when the width cap bound, clamped width only. `.pov` files written by those tools (POV1, row-major, top first) did not match the 4-byte column-major files the Teensy read.

**Root Cause**: Every web path stored RGB top-first, and `displayImage()` copies `pixels[column][i]` to LED `i`. Nothing reversed the rows. The sequence page ignored each file's dimensions. The Teensy SD reader never looked for the POV1 header.

**Solution**: `scalePovImageRow` samples the bottom source row into output row 0. That is the only flip for `POST /api/image`. The page's Flip Vertical box flips before that, so it is an extra flip and defaults off. Sequence deploy sizes each image with the same fit as `fitPovImageSize`. Python defaults are height 32 and shrink height when the width cap binds; their files stay top-first. The Teensy reads POV1 (and reverses those rows) and still reads its own 4-byte column-major saves without a second flip. Built-in demos are drawn in display order and are not flipped at draw time.

**Prevention**: Do not flip in the browser and in the scaler. Row 0 in the LED buffer is the bottom of the picture. ADR-021.

---

### 2026-12-12 — BUG-012: Image upload taller than 32 rows wrote past the pixel array

**Issue**: A raw RGB upload with height above 32 was stored in `pixels[x][y]`. The array is 400 columns by 32 rows. Height 33–64 passed the Teensy check (`IMAGE_HEIGHT * 2`) and the ESP32 check (`MAX_IMAGE_HEIGHT` 64) and wrote into the next column.

**Root Cause**: The bounds test used twice the strip height. The "resize" path only rewrote the width and height numbers; it did not resample, and the write still allowed `y < 64`.

**Solution**: `POST /api/image` scales the buffered RGB to height 32 with proportional width, capped at 400. When the width cap binds, height shrinks so the aspect ratio holds. `receiveImage()` drops a frame whose width or height is outside the array, and the pixel write requires `y < IMAGE_HEIGHT`.

**Prevention**: Keep `IMAGE_HEIGHT` and `kPovImageHeight` the same (the sketch static-asserts it). Scale before the UART frame. Do not index `pixels[][]` with a limit other than the array size.

---

### 2026-12-12 — BUG-011: UART payload byte 0xFE ended the frame early

**Issue**: Image pixels, pattern colors, and live-frame bytes of 254 (`0xFE`) truncated the command. The Teensy then parsed the leftover bytes as a new frame whenever the next `0xFF` showed up.

**Root Cause**: `processSerialCommands()` treated the first `0xFE` after 4 bytes as the trailer for every command except `0x16` and `0x17`. Those two were already sized by their length byte. The ESP32 already wrote a length, and the Teensy ignored it. The same early-trailer read applied to battery replies (`0xBE`, `0xB1`), whose voltage bytes can be `0xFE`.

**Solution**: Every command frame is sized from its length field. `0x02` uses the 16-bit pixel count: the frame is 9 bytes plus that count. `0xFE` is the trailer only after those bytes. Battery and battery-config replies are read by count (8 and 9), the same way spin and self-test replies already were.

**Prevention**: When a new command's payload can hold any byte, size the frame from `LEN` on both the sender and the receiver. Do not scan the payload for `0xFE`.

---

### 2025-xx-xx — BUG-001: EXTMEM / ps_malloc() allocation silently returns NULL

**Issue**: Large frame buffer (e.g. `CRGB imageBuffer[MAX_FRAMES][32]`) declared in normal RAM causes hard-fault or garbage display on Teensy 4.1 / ESP32-S3.

**Root Cause**: Large arrays exceed the on-chip SRAM limit. Teensy 4.1 has ~1 MB SRAM but PSRAM requires explicit allocation via `EXTMEM` keyword or `ps_malloc()`. ESP32-S3 has 8 MB PSRAM (N16R8 variant) but it is also opt-in.

**Solution**:
- Teensy 4.1: prefix large global arrays with `EXTMEM` → `EXTMEM CRGB imageBuffer[MAX_FRAMES][32];`
- ESP32-S3: use `ps_malloc()` at runtime; check return value before use.
- Always verify PSRAM is detected at boot: print `ESP.getPsramSize()` / check `external_psram_size`.

**Prevention**: Any buffer that could exceed ~200 KB must use EXTMEM/ps_malloc. Add a compile-time `static_assert` on buffer sizes if possible.

---

### 2025-xx-xx — BUG-002: Image displays with wrong aspect ratio / squashed

**Issue**: Uploaded image appears horizontally squashed or stretched when poi is spun.

**Root Cause**: Image width (number of frame slices) was calculated incorrectly. HEIGHT matches the display LED count (`g_displayLeds`, 32 by default). WIDTH is derived from the source aspect ratio: `frame_count = round(original_width * (display_leds / original_height))`.

**Solution**: Re-run image conversion with corrected aspect-ratio formula. Verify output dimensions match expected frame count before uploading.

**Prevention**: The web upload endpoint and `image_converter.py` both apply this formula automatically. If writing a custom pipeline, always derive width from aspect ratio — never hardcode a fixed frame count.

---

### 2025-xx-xx — BUG-003: FastLED APA102 output corrupted without a 5 V level shifter

**Issue**: LEDs display random colors or fail to respond despite correct wiring.

**Root Cause**: Teensy 4.1 GPIO outputs 3.3 V logic; APA102 DATA/CLOCK inputs expect 5 V logic. Without level shifting the signal is unreliable, especially at higher clock speeds or cable lengths over about 10 cm.

**Solution**: Use an SN74AHCT125 quad buffer for data (pin 11) and clock (pin 13): two channels on the breadboard, all four on the carrier v1 with one data and one clock driver per strip. VCC = 5 V, the used channels' OE tied to GND. (Originally two SN74AHCT1G125; swapped to the quad part on 2026-12-16 because the single-gate part is unavailable.) A MOSFET module plus a dark sacrificial LED is only a fallback: set the sacrificial count to 1. The default count is 0, so all 32 LEDs display.

**Prevention**: Fit the buffer before blaming the strip. Confirm `COLOR_ORDER` (firmware default BGR) with a known red before chasing wiring.

---

### 2025-xx-xx — BUG-004: Serial communication drops frames between Teensy and ESP32

**Issue**: Pattern changes or image data from ESP32 are occasionally missed by Teensy, causing display to freeze or revert.

**Root Cause**: 115200 baud UART between Teensy TX1/RX1 (pins 0-1) and ESP32 RX2/TX2 (GPIO 16/17) lacks flow control. If Teensy is busy in FastLED `show()`, it can miss incoming bytes.

**Solution**: Implement a simple packet framing protocol with start/end markers and ACK. Buffer incoming serial on the Teensy side using an ISR-driven ring buffer so bytes are never dropped during LED update.

**Prevention**: Never rely on raw byte streaming at 115200 without framing. Use length-prefixed packets or delimiter-based framing for all Teensy↔ESP32 messages.

---

### 2025-xx-xx — BUG-005: ESP32-S3 not detected / PSRAM shows 0 bytes

**Issue**: `ESP.getPsramSize()` returns 0 on ESP32-S3 N16R8 board despite PSRAM being physically present.

**Root Cause**: Arduino/PlatformIO board definition defaults to no-PSRAM variant. Must explicitly select the "ESP32S3 Dev Module" board with PSRAM mode set to "OPI PSRAM" (for N16R8).

**Solution**: In Arduino IDE → Tools → PSRAM → OPI PSRAM. In platformio.ini: `board_build.arduino.memory_type = qio_opi`.

**Prevention**: Always verify PSRAM at boot with a printed diagnostic. Add to ESP32 setup(): `Serial.printf("PSRAM: %u bytes\n", ESP.getPsramSize());` and halt if 0 when PSRAM is required.

---

### 2025-xx-xx — BUG-006: mDNS name is not `povpoi.local`

**Issue**: Browser cannot open a fixed `http://povpoi.local`. The raw IP `192.168.4.1` works on the AP.

**Root Cause**: The firmware sets the hostname to `povpoi-` plus a short device id (`mdnsHostname` in `esp32_firmware.ino`) and prints `http://<that>.local` at boot. There is no `povpoi.local` registration. Windows mDNS is also inconsistent.

**Solution**: Use `http://192.168.4.1` on the AP. Use the hostname from the ESP32 serial log if you want mDNS.

**Prevention**: Do not document a fixed `povpoi.local`.

---

### 2026-11-21 — BUG-007: Closed. There is one Teensy sketch

**Issue**: Notes said a second PlatformIO Teensy firmware had incomplete command processing.

**Root Cause**: That second tree is not in the repository. The only Teensy sketch is `firmware/teensy_firmware/teensy_firmware.ino`. PlatformIO builds it from the root `platformio.ini` (`pio run -e teensy41`). Arduino IDE opens the same file.

**Solution**: Change `firmware/teensy_firmware/teensy_firmware.ino`. Do not add another Teensy tree.

**Prevention**: See ADR-001. PlatformIO is the preferred build. Arduino IDE is an alternate uploader for the same sketch.

---

### 2025-xx-xx — BUG-008: Image buffer 2D array indexing — frame vs. LED axis confusion

**Issue**: Display shows image rotated 90° or scrambled because frame slices and LED indices were swapped in the buffer access code.

**Root Cause**: The image buffer is `CRGB buffer[frame_count][NUM_LEDS]` — first index is the time/column (frame slice), second is the LED row (pixel). Inverting these gives incorrect output.

**Solution**: Always access as `buffer[frame_index][led_index]`. In POV display loop: outer loop over `frame_index` (advances with rotation), inner maps to LED strip positions.

**Prevention**: Add a comment block near the buffer declaration explaining axis convention. The HEIGHT axis (32 LEDs) is always the second index; the WIDTH/time axis is always the first.

---

### 2026-11-25 — BUG-009: Android Gradle wrapper older than AGP 8.13

**Issue**: The Capacitor Android project could not run `assembleDebug`. Android Gradle Plugin 8.13.0 rejected the Gradle 8.9 wrapper.

**Root Cause**: AGP 8.13 requires Gradle 8.13. The wrapper in `firmware/esp32_firmware/webui/android/gradle/wrapper/gradle-wrapper.properties` was still 8.9. npm workspaces also hoist `@capacitor/*` to the repo-root `node_modules`, while the committed `capacitor.settings.gradle` points at `webui/node_modules`.

**Solution**: The wrapper distribution is Gradle 8.13. CI installs from the repo root (`npm ci`), builds the web app, runs `npx cap sync android` (which rewrites the Gradle includes to the hoisted `node_modules`), then `./gradlew assembleDebug`.

**Prevention**: When Capacitor or the Android Gradle Plugin version changes, set the wrapper to that plugin's minimum Gradle version before expecting a CI APK.

---

### 2026-12-06 — BUG-010: INA219 calibration comments did not match the register

**Issue**: `BatteryMonitor.h` stored calibration 4096 and described it as 10 A through a 0.004 Ω shunt. The same comment computed `0.04096 / (0.004 * 10) = 1024`. `getCurrent()` multiplied the register by 0.001 and also mentioned 2.56 mA/bit and 0.1 A/bit. The config word `0x399F` is the ±320 mV / 32 V profile, not a 40 mV range. Capacity was 1500 mAh.

**Root Cause**: The header was never compiled into the sketch, so the contradictory comments were not checked against a reading. 4096 is the usual 0.1 Ω breakout value (100 µA per bit), not the 0.004 Ω figure.

**Solution**: Document a 0.1 Ω shunt, keep calibration 4096, scale current by 0.0001 A per bit, and default the pack to 1300 mAh. The sketch includes the header.

**Prevention**: If the breakout shunt is not marked R100, change `kIna219ShuntOhms` and `kIna219Calibration` together and check `GET /api/battery` against a meter.

---
