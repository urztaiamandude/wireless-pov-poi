# Pairing and sync

Two mechanisms exist in `firmware/esp32_firmware`. They do not do the same job. Neither has been proven on two physical poi. Treat both as experimental.

| Path | Code | What it actually does |
|---|---|---|
| ESP-NOW | `src/espnow_sync.h`, routes under `/api/multipoi/` | Pairing and live control. This is the path the firmware uses for mirror and per-peer commands. |
| Legacy HTTP | `/api/sync/*`, mDNS `_povpoi._tcp` | A peer list plus a settings POST that the receiver does not apply. |

## ESP-NOW pairing

Saved peers, the sync mode, and the last show (mode, index, pattern bytes, brightness, frame rate, and the show sequence) are stored in ESP32 Preferences under the namespace `poi_sync`. A reboot re-registers those MACs with ESP-NOW and marks them offline until a heartbeat arrives. `autoPair` defaults to false. Nothing in the sketch turns it on.

`syncGroup` from `POST /api/device/config` is stored and is not consulted here. Two poi do not pair because they share a group name.

### How a pair is made

Both poi have to be in the pairing window. `POST /api/multipoi/pair` opens that window for 30 seconds (`kSyncPairingWindowMs`) and broadcasts `MSG_PAIR_REQUEST` (`0x01`).

1. The request payload is the sender MAC, a 24-character name, and `accepted = 0`.
2. The receiver accepts a **new** MAC only while its own window is open. It registers the ESP-NOW peer, marks the slot `PEER_PAIRED` (state 3), and replies `MSG_PAIR_RESPONSE` (`0x02`) with `accepted = 1`. A request outside the window is ignored.
3. A MAC that is already saved is accepted again without the window, so a reboot can resume the pair.
4. The initiator records the peer when it sees `accepted = 1` during its window.
5. `POST /api/multipoi/unpair` sends `MSG_UNPAIR` (`0x03`) and deletes the peer from RAM and from Preferences. A body `{"index": N}` drops one peer. No index drops all of them. The Teensy clock offset is cleared.

Heartbeats (`MSG_HEARTBEAT`, `0x20`, version 2) are broadcast about once a second. A paired peer is `online` when a packet from it arrived in the last 10 seconds. A saved peer with no packet yet stays offline (`lastSeen` 0). Heartbeats do not create a pair. `PEER_DISCOVERING` and `PEER_PAIR_SENT` are defined and not assigned by the pairer.

Encryption is off. The wire header is `0x4E 0x50`, message type, sequence, payload. The largest send buffer is 250 bytes.

### Leader

The poi with the lowest MAC among the saved peers is the leader. A poi with no peers is `solo` and keeps its own show. `GET /api/multipoi/status` reports `role` as `solo`, `leader`, or `follower`.

Only the leader sends `MSG_SYNC_TIME` (`0x30`), and only while mirror mode has an online peer. The follower sets the Teensy offset (`0x08`) to `leaderMillis - localMillis + rtt/2`. Round-trip samples over 50 ms are dropped, so a busy loop leaves the correction at 0 and the one-way leader clock is still applied. The follower answers `MSG_TIME_PING` (`0x31`) with `MSG_TIME_PONG` (`0x32`). Leaving mirror mode, or unpairing the last peer, sends offset 0. The leader does not adopt the follower's clock.

### Show heartbeat

In mirror mode the leader's heartbeat carries the whole show and `stateSeq`: mode, index, pattern index and type, both RGB colors, speed, brightness (clamped to 199), and frame rate. The same snapshot is broadcast again when the show changes. A follower applies a heartbeat whose sequence is newer than the last one it applied, including the first heartbeat after it reboots. The same sequence with different bytes means the follower's own edit has not been adopted yet, so it sends `MSG_SHOW_PROPOSE` (`0x21`) again instead of reverting.

An edit made on the follower is applied locally and proposed to the leader. The leader copies it, bumps `stateSeq`, and heartbeats it. After a reboot the leader restores the saved show onto its Teensy and keeps broadcasting that sequence, so a follower that missed a command or rebooted converges without a new pair.

This catch-up broadcast is the Supernova V2 pattern (full state about once a second). One side publishing it is the SmartPoi main/auxiliary split, with the leader chosen by MAC so a reboot does not depend on which poi booted first. See [CREDITS.md](../CREDITS.md).

### Sync mode

`POST /api/multipoi/syncmode` with `"mirror"` (or `0`) or `"independent"` (or `1`). Default after a blank store is mirror. The choice is saved.

**Mirror is still partial.** The show heartbeat and the immediate `MSG_SET_*` messages carry:

- display mode and index
- pattern slot, type, two RGB colors, and speed (not an image)
- brightness, clamped to `MAX_BRIGHTNESS` (199)
- frame rate
- the leader clock, as above

Mirror does **not** send image uploads, sequences, live frames, SD operations, or the LED-count configuration. A power-mode change is not a message of its own; the frame-rate write, and a brightness write if the cap lowered it, are the bytes that go out.

**Independent** turns the show heartbeat and the clock off. `POST /api/multipoi/peercmd` can still unicast `mode`, `pattern`, `brightness`, or `framerate` to one peer index. `MSG_PEER_CMD` (`0x40`) is defined and not sent. The unicast uses the same `MSG_SET_*` types as mirror, and a paired receiver still applies those. Independent mode does ignore the show heartbeat and `MSG_SYNC_TIME`.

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
10. Uploading an image still does not copy it to the other poi.

`{"status":"ok","message":"Pairing window open","windowMs":30000}` means the window was opened and the request was queued. It does not mean the other poi answered.

### Future UI controls

The web UI is unchanged. When it grows a sync screen, these are the controls and readouts to add. They are already on `GET /api/multipoi/status`:

- Pair, on each poi, opening the 30 second window, with `pairingWindowRemainingMs` as the countdown
- Unpair
- Sync mode `mirror` / `independent` (the route exists; the React app does not call it)
- Role readout: `solo`, `leader`, or `follower` (the lowest MAC is chosen; the user does not assign it)
- `stateSeq` and `lastAppliedSeq`, so a dropped poi can be seen catching up
- `sendsClock`

The window length is the constant `kSyncPairingWindowMs`. There is no runtime setting for it.

## Legacy HTTP sync

This is a stub. Do not use it to copy a show.

| Route | Behavior |
|---|---|
| `GET /api/sync/status` | This device's id, name, group, `autoSync`, `syncInterval` (milliseconds, default 30000), and the mDNS peer table (at most 5). |
| `POST /api/sync/discover` | Runs mDNS discovery and returns who answered. |
| `GET /api/sync/data` | Live brightness, frame rate, mode, and index, plus a hardcoded image list (ids 0–2) and a hardcoded pattern list (ids 0–17). Pattern 18 is missing. This is not the SD card. |
| `POST /api/sync/push` | Prints the body and returns `{"status":"ok","message":"Sync data received"}`. The settings are not applied. |
| `POST /api/sync/execute` | Requires `peerId`. Other JSON fields are ignored. It GETs the peer's `/api/sync/data` and POSTs local settings to `/api/sync/push`. The reply always says `itemsSynced: 1`, `imagesAdded: 0`, `patternsAdded: 0`, `settingsUpdated: true`, including when the peer was offline and nothing was sent. |

`autoSync` defaults to false. When it is true, `loop()` calls `performSync` on an online legacy peer. That call has the same limit: the receiver does not apply the POST.

There is no timestamp merge, no user-selected direction, and no image or pattern transfer on this path.

## Known gaps

- Mirror does not copy images, sequences, or live frames.
- Independent mode still applies a paired `MSG_SET_*` (that is how `peercmd` is delivered). It does ignore the show heartbeat and the clock.
- `syncGroup` does not select who may pair.
- Legacy HTTP sync does not apply received settings and does not sync content.
- None of this has been confirmed on two real poi.
