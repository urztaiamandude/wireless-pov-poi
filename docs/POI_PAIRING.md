# Pairing and sync

Two mechanisms exist in `firmware/esp32_firmware`. They do not do the same job. Neither has been proven on two physical poi. Treat both as experimental.

| Path | Code | What it actually does |
|---|---|---|
| ESP-NOW | `src/espnow_sync.h`, routes under `/api/multipoi/` | Pairing and live control. This is the path the firmware uses for mirror and per-peer commands. |
| Legacy HTTP | `GET /api/sync/status`, `POST /api/sync/discover`, `GET /api/sync/data` | An mDNS peer table. `POST /api/sync/push` and `POST /api/sync/execute` are removed. |

## ESP-NOW pairing

Saved peers, the sync mode, and the last show (mode, index, pattern bytes, brightness, frame rate, and the show sequence) are stored in ESP32 Preferences under the namespace `poi_sync`. A reboot re-registers those MACs with ESP-NOW and marks them offline until a heartbeat arrives. `autoPair` defaults to false. Nothing in the sketch turns it on.

`syncGroup` from `POST /api/device/config` is stored and is not consulted here. Two poi do not pair because they share a group name.

### How a pair is made

Both poi have to be in the pairing window. `POST /api/multipoi/pair` opens that window for 30 seconds (`kSyncPairingWindowMs`) and broadcasts `MSG_PAIR_REQUEST` (`0x01`). The window closes when those 30 seconds are up, including when `millis()` wraps, and it does not open again on its own.

1. The request payload is the sender MAC, a 24-character name, `accepted = 0`, and the sender's group key.
2. The receiver accepts a MAC only while its own window is open. It registers the ESP-NOW peer, marks the slot `PEER_PAIRED` (state 3), and replies `MSG_PAIR_RESPONSE` (`0x02`) with `accepted = 1` and the group key the pair will use. A request outside the window is ignored and not answered.
3. A saved pair does not need that exchange again. After a reboot the next authenticated heartbeat resumes it.
4. The initiator records the peer when it sees `accepted = 1` during its window. Two poi that are both new keep the key whose owner MAC is lower. A poi that already has a saved key keeps it, and the other side copies that key.
5. `POST /api/multipoi/unpair` sends `MSG_UNPAIR` (`0x03`) and drops that MAC from the paired list. A body `{"index": N}` drops one peer. No index drops all of them. The Teensy clock offset is cleared. Dropping the last peer generates a new group key and still keeps that MAC's receive counter. A missed unpair can bring the old key back on the next pair, and the counter has to still be there. Every removal keeps the counter in the same Preferences blob as the paired peers (version 4). The blob holds six removed MACs. Pairing that MAC again removes it from that list. A version 3 blob still loads. Its older separate `retired` key is read only for that blob. A version 2 blob is ignored and the poi has to pair again.

Heartbeats (`MSG_HEARTBEAT`, `0x20`, version 2) are broadcast about once a second. A paired peer is `online` when a packet from it arrived in the last 10 seconds. A saved peer with no packet yet stays offline (`lastSeen` 0). Heartbeats do not create a pair. `PEER_DISCOVERING` and `PEER_PAIR_SENT` are defined and not assigned by the pairer.

ESP-NOW encryption stays off, because a broadcast cannot be encrypted and the heartbeat is a broadcast. Every message except the pair exchange carries a little-endian counter and an 8-byte HMAC-SHA256 under the group key. The tag covers the sender MAC, the destination MAC, and the frame. A captured frame fails the check when it is resent from another address or to another poi. A receiver accepts a tag for its own MAC or for the broadcast address. A packet with a bad tag, or a counter that is not newer than the last accepted counter from that MAC, is dropped. The wire header is `0x4E 0x50`, message type, sequence, then the counter on authenticated messages, then the payload and the tag. The largest send buffer is 250 bytes. The send counter is saved with the show, and a reboot adds 256 before the next send, which covers the heartbeats that can go out between saves. Dropping the last peer generates a new group key and keeps that send counter. It also keeps the receive counter. A missed unpair can make the next pair adopt the old key, and a cleared counter would accept a captured frame. A pair frame does not change either counter. It is cleartext, so a value in it cannot be used to move a watermark. Someone who hears the pairing exchange can learn the key. A radio that only hears later heartbeats cannot. A future control can set the group key from the phone so the window is not the only time the key is on the air.

### Leader

The poi with the lowest MAC among the saved peers is the leader. A poi with no peers is `solo` and keeps its own show. `GET /api/multipoi/status` reports `role` as `solo`, `leader`, or `follower`.

Only the leader sends `MSG_SYNC_TIME` (`0x30`), and only while mirror mode has an online peer. The follower computes `leaderMillis - localMillis + rtt/2`. Round-trip samples over 50 ms are dropped, so a busy loop leaves the correction at 0 and the one-way leader clock is still applied. UART `0x08` then carries the ESP32 synced millisecond clock (`localMillis + offset` on the follower, leader `millis()` on the leader). The Teensy latches `offset = received - teensyMillis`, so a Teensy reboot does not keep an offset from the previous uptime. The leader refreshes its own Teensy on the same 5 s clock period. The follower answers `MSG_TIME_PING` (`0x31`) with `MSG_TIME_PONG` (`0x32`). Leaving mirror mode, or unpairing the last peer, sends `0` and clears the latch. The leader does not adopt the follower's clock.

### Show heartbeat

In mirror mode the leader's heartbeat carries the whole show and `stateSeq`: mode, index, pattern index and type, both RGB colors, speed, brightness (clamped to 199), and frame rate. The same snapshot is broadcast again when the show changes. A follower applies a heartbeat whose sequence is newer than the last one it applied, including the first heartbeat after it reboots. The same sequence with different bytes means the follower's own edit has not been adopted yet, so it sends `MSG_SHOW_PROPOSE` (`0x21`) again instead of reverting.

An edit made on the follower is applied locally and proposed to the leader. The leader copies a proposal only when its edit id is strictly newer than the last one taken from that poi, then bumps `stateSeq` and heartbeats it. Mirror mode does not apply `MSG_SET_*`. Those messages are the independent-mode `peercmd` path. A local edit while independent does not replace the saved mirror show. Entering mirror again republishes the leader's show, and a follower clears the sequence it last applied so the next heartbeat is taken even when the number matches. Pairing or unpairing also clears that applied sequence. After a reboot the leader restores the saved show onto its Teensy and keeps broadcasting that sequence, so a follower that missed a command or rebooted converges without a new pair.

This catch-up broadcast is the Supernova V2 pattern (full state about once a second). One side publishing it is the SmartPoi main/auxiliary split, with the leader chosen by MAC so a reboot does not depend on which poi booted first. See [CREDITS.md](../CREDITS.md).

### Sync mode

`POST /api/multipoi/syncmode` with `"mirror"` (or `0`) or `"independent"` (or `1`). Default after a blank store is mirror. The choice is saved.

The show heartbeat carries:

- display mode and index
- pattern slot, type, two RGB colors, and speed
- brightness, clamped to `MAX_BRIGHTNESS` (199)
- frame rate
- the leader clock, as above

Paired poi keep the same user storage whether playback is mirror or independent. An image upload, deletion, or rename, and a bank, pattern, or sequence write, is copied to the other poi under the same filename or stem. The follower stores the image with UART `0x0C` then `0x02`, and in mirror mode loads it by stem with `0x24`. A rename rewrites bank references on both cards. `GET /api/storage/sync` reports `solo`, `synced`, `queued`, `offline`, `failed`, or `conflict`. A local save that the peer did not receive is not reported as a matched pair.

Conflict policy: each object has a revision in `/poi_sync/manifest.bin`. The higher revision wins. A missing name is not a delete. Only a newer tombstone deletes. A rename, upload, delete, bank write, pattern save, or sequence write loads the manifest and checks that the change can be recorded before the card is changed. If the record still fails after a rename, the rename is reversed and the original name stays live, so the next scan does not delete the restored file. A properly recorded newer change still wins, including a follower edit made while the leader was offline. The pairing leader, the lowest MAC among saved peers, is the recovery source. When sync is recovering from a failure, or the cards disagree in a way revision cannot settle, such as equal revisions with different bytes, the follower copies the leader. A blank or freshly formatted card is filled from the peer and is never used to wipe the other card. If the leader card is blank or unreadable, the follower is not erased and the state is reported as `conflict` or `failed`. The lower MAC drives reconnect reconcile. A copy received from a peer is not sent back. Battery limits, LED config, gyro calibration, and pairing keys stay local.

A tombstone is dropped only after both poi have saved that deletion and both cards no longer have the file. The peer being offline, a failed transfer, or a failed manifest save leaves the tombstone in place. Each poi first records that it has seen the peer's matching tombstone, then drops its own copy only after the peer has recorded the same observation or has already cleared. A missing record after that clear is still not a file, so the deletion stays in place if one poi clears before the other. The manifest stores a clock. A later upload of the same name takes the next clock value, which is newer than any tombstone either poi has issued. Version 1 manifests still load; the clock starts at the highest saved revision.

A failed manifest read or a failed card listing does not replace the saved history and does not report `synced`. A failed copy stays `failed` until a later transfer or reconcile succeeds. A live announce stays `queued` until the file is present and its CRC matches. A bank file copied between poi stays within 24000 bytes so it can be loaded again. Pattern names are 1–31 characters, the same limit the card and the manifest use. A timed-out image or sequence show copy does not mark paired storage failed.

In mirror mode a `POST /api/image` or `POST /api/sequence` is also copied to every paired peer. The scaled RGB (row 0 is LED 0) does not fit one ESP-NOW frame, so the sender unicasts `MSG_CONTENT_BEGIN` (`0x50`), then `MSG_CONTENT_CHUNK` (`0x51`) packets of at most 230 data bytes, and the receiver answers each with `MSG_CONTENT_ACK` (`0x52`) and a bitmap of the chunks it holds. Chunks are accepted only from the peer that sent the begin. A missing chunk is sent again. The reassembled bytes must match the CRC-32 in the begin packet before the receiver writes UART `0x0B`/`0x02` or `0x04` through `g_teensyUart` and waits for the Teensy ack. A busy writer or a missing ack leaves the receive buffer held so the next `loop()` can retry. A stored slot stays in 0–127 and advances `nextImageSlot` so a later local upload does not reuse it. The receiver caches the copy and does not send it back. A begin that arrives while that buffer is held is retried for up to 16 seconds. A sequence body is applied only when the slot is 1–4, the item count is 1–10 and matches the length, and each pattern index is 0–18. When a peer comes back online, or mirror starts, only the leader sends the last cached image and sequence. After an ESP32 reboot that cache is empty until the next upload on a poi that still holds it. Mirror still does **not** send live frames, SD load/save, or the LED-count configuration. An SD load never gives the ESP32 the pixels, so that path cannot copy the image. A power-mode change is not a message of its own; the frame-rate write, and a brightness write if the cap lowered it, are the bytes that go out.

**Independent** turns the show heartbeat, the clock, and image/sequence copy off. `POST /api/multipoi/peercmd` can still unicast `mode`, `pattern`, `brightness`, or `framerate` to one peer index. `MSG_PEER_CMD` (`0x40`) is defined and not sent. The unicast uses `MSG_SET_*`. A paired receiver applies a `MSG_SET_*` only when the packet is tagged for its own MAC and the poi is in independent mode. A broadcast `MSG_SET_*` is ignored, same as the show heartbeat and `MSG_SYNC_TIME`. Mirror mode ignores every `MSG_SET_*`. A local edit in independent mode does not replace the saved mirror show.

### What you can try on two poi

1. Flash both ESP32 boards from this branch, and both Teensies if they are not already on a build that accepts UART `0x08`.
2. Join each poi's `POV-POI-WiFi` in turn.
3. Optional: `POST /api/device/config` with a `deviceName`. The sync group is not used.
4. Within the same 30 seconds, `POST /api/multipoi/pair` on **both** poi. Pairing one of them does nothing.
5. `GET /api/multipoi/status` on both. `hasPairedPeer` becomes true only after a peer is paired and a heartbeat has arrived (about a second, and then within 10 seconds). The lower MAC reports `role` `leader` and `sendsClock` true. The other reports `follower`.
6. With `syncMode` `"mirror"`, change mode, pattern, brightness, or frame rate on the leader. The follower should follow within a second even if you power it off during the change and power it back on.
7. Make the same change on the follower. The leader should adopt it and the follower should stay there. `stateSeq` on the leader increases. Brightness above 199 is stored and sent as 199.
8. Reboot either board. The pair is still in `GET /api/multipoi/status` (offline until the heartbeat). Do not pair again. The follower catches up to the leader's saved show.
9. `POST /api/multipoi/unpair` on one poi. The clock offset on a poi with no peers returns to 0.
10. Upload, delete, or rename an image on one poi, in mirror or independent mode. The other poi should store the same stem. A bank save, pattern save, or sequence upload should land on both cards. A live frame still does not copy. If the peer is offline, `GET /api/storage/sync` reports `offline`, and the cards reconcile when it returns.

`{"status":"ok","message":"Pairing window open","windowMs":30000}` means the window was opened and the request was queued. It does not mean the other poi answered.

### Future UI controls

The web UI is unchanged. When it grows a sync screen, these are the controls and readouts to add. They are already on `GET /api/multipoi/status`:

- Pair, on each poi, opening the 30 second window, with `pairingWindowRemainingMs` as the countdown
- Unpair
- Sync mode `mirror` / `independent` (the route exists; the React app does not call it)
- Role readout: `solo`, `leader`, or `follower` (the lowest MAC is chosen; the user does not assign it)
- `stateSeq` and `lastAppliedSeq`, so a dropped poi can be seen catching up
- `sendsClock`
- A group key set from the phone, so the pairing window is not the only time that key is on the air. The key is generated on the poi today.

The window length is the constant `kSyncPairingWindowMs`. There is no runtime setting for it.

## Legacy HTTP sync

These routes only list mDNS peers. They do not copy a show. `POST /api/sync/push` and `POST /api/sync/execute` are gone: the first acknowledged a body it did not apply, and the second reported `settingsUpdated: true` even when nothing was sent. Use `/api/multipoi/*` and mirror mode.

| Route | Behavior |
|---|---|
| `GET /api/sync/status` | This device's id, name, group, `autoSync`, `syncInterval` (milliseconds, default 30000), and the mDNS peer table (at most 5). |
| `POST /api/sync/discover` | Runs mDNS discovery and returns who answered. |
| `GET /api/sync/data` | Live brightness, frame rate, mode, and index, plus a hardcoded image list (ids 0–2) and a hardcoded pattern list (ids 0–17). Pattern 18 is missing. This is not the SD card. |

`autoSync` is still stored. `loop()` no longer POSTs settings to a legacy peer.

## Known gaps

- Live frames and LED-count configuration stay local. User SD storage is copied whenever the poi are paired. After an ESP32 reboot the revision manifest is read back from the Teensy card.
- `syncGroup` does not select who may pair.
- None of this has been confirmed on two real poi.
