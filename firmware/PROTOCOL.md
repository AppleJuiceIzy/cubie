# Cubie BLE protocol v1

This is the single source of truth shared by the firmware (this repo) and the Lovable web app. Change both sides together.

**Transport:** BLE GATT. The browser connects directly with Web Bluetooth. No Wi-Fi.

**Advertised name:** `Cubie-XXXX`, where XXXX is the last 2 bytes of the MAC in hex.

**Byte order:** all integers are little-endian.

## Service `0c1cce0b-ae88-4735-aa84-f82a52c96840`

| Characteristic | UUID | Props | Size |
|---|---|---|---|
| Orientation | `df647422-2b32-4a07-b61b-b6cdeb6f0a97` | notify | 9 B |
| State | `ecb4eaf7-2901-4766-987b-368b068e16b3` | read, notify | 8 B |
| Log | `87439c44-e5dd-44ee-ab5d-5dd67bcc59d0` | notify | 13 B |
| Command | `d75dc4f4-a849-4390-b025-85669006b271` | write | 1–5 B |

Every packet is 20 bytes or less, so it works at the default BLE MTU.

### Orientation (notify, about 30 Hz while connected)
| Offset | Type | Field |
|---|---|---|
| 0 | int16 | w × 32767 |
| 2 | int16 | x × 32767 |
| 4 | int16 | y × 32767 |
| 6 | int16 | z × 32767 |
| 8 | uint8 | face up (0–5), or 255 while moving |

- **Convention:** the quaternion rotates vectors from the **cube/sensor frame into the world frame**. The world is Z-up, with Z pointing away from gravity.
- **At rest:** with the cube flat and +Z up, q is identity apart from yaw.
- **Yaw:** there's no magnetometer, so yaw (spin around the vertical) is arbitrary and drifts slowly. Tilt and flips are accurate.

### State (read, plus notify on face change and every 5 s)
| Offset | Type | Field |
|---|---|---|
| 0 | uint8 | current face (0–5), 255 if none yet |
| 1 | uint8 | battery % (255 = unknown) |
| 2 | uint16 | battery mV |
| 4 | uint32 | seconds the current face has been up |

### Log entry (notify)
| Offset | Type | Field |
|---|---|---|
| 0 | uint32 | seq (increments forever, survives reboot) |
| 4 | uint8 | face in bits 0–6 (`face = byte & 0x7F`); bit 7 set = start is approximate (since v1.4) |
| 5 | uint32 | start, unix epoch seconds |
| 9 | uint32 | duration seconds |

- **Session:** the continuous time one face stayed up. A session ends when a *different* face becomes stable (400 ms). Brief moving moments don't end it.
- **Short sessions:** anything under **10 s** is not logged.
- **Storage:** entries are kept in flash (NVS ring buffer, 200 entries) until acknowledged.
- **Live:** when a session closes while connected, the cube notifies that entry right away.
- **Live:** a session that closes before the clock is synced isn't sent live; it goes out in the next DUMP after a TIME_SYNC.
- **Timestamps:** see "Session dating (v1.4)" below. The cube never sends an entry it can't date yet, so start is never 0 from firmware 1.6 on. (Older firmware sent start = 0 for unknown; the web app should still skip those.)
- **Power loss:** the open session survives a power cut. The cube saves it every 2 minutes and logs it on the next boot, lasting until the last save.

### Command (write, opcode + payload)
| Opcode | Payload | Meaning |
|---|---|---|
| 0x01 | uint32 epoch | TIME_SYNC: set the clock |
| 0x02 | uint32 seq | ACK: delete all log entries with seq ≤ this (undated entries are never deleted) |
| 0x03 | none | DUMP: notify every un-acked dated entry in seq order, about 20 ms apart |
| 0x04 | none | BUZZ: 120 ms test buzz |
| 0x05 | uint8 | BRIGHTNESS: set brightness 0–255 (not persisted) |
| 0x06 | none | Forget Wi-Fi and key, then reboot into the setup portal (see Battery alerts v1) |
| 0x07 | face u8, r u8, g u8, b u8 | SET_FACE_COLOR: set the LED colour of face 0–4 (see v1.3 below) |

**Web app connect sequence:**
1. Subscribe to all notifications.
2. Read State.
3. Send TIME_SYNC.
4. Send DUMP. (It must come after TIME_SYNC: undated entries are only sent once the clock is set.)
5. Upsert the entries.
6. Send ACK with the highest seq stored.

## Faces
Face 5 is the cube's "face" (googly eyes in the app). It isn't an activity: the web app never labels it and leaves its sessions out of stats. The firmware still logs it like any other face.

**Hardware note (no protocol change):** face 5 carries a 0.96" OLED that shows animated googly eyes matching the app's. The cube drives it locally: blinks and glances, happy eyes on every flip, sleepy eyes below 20% battery, a relaxed face while face 5 is up, and the battery % for 3 s after a flip. Nothing about it is sent over BLE or Wi-Fi.

Faces 0–4 are customizable from the web app, including their LED colours (see v1.3 below). The table shows the defaults. Face 5 is always warm white.

| # | Axis up | Default activity | Default colour | LED on this face |
|---|---|---|---|---|
| 0 | +X | study | #2D6BFF | yes |
| 1 | -X | gym | #FF3B30 | yes |
| 2 | +Y | edit | #A855F7 | yes |
| 3 | -Y | break | #34D399 | yes |
| 4 | +Z | social | #F4C03C | yes |
| 5 | -Z | none (the googly-eyes face) | #FFF6E0 | no LED; has the eyes OLED |

**Rendering in three.js (Y-up):**
- Build the cube model in sensor axes, with each face's current colour on its axis.
- Apply q to an inner group, inside a parent group rotated **-90° about X**. That maps sensor Z-up onto three.js Y-up.
- A "Set home" button stores a yaw offset so the on-screen cube faces the camera the same way the real one faces you.

---

# Battery alerts v1 (Wi-Fi, on demand)

**Wi-Fi is only for battery alerts and battery heartbeats.** The cube turns Wi-Fi on, sends one HTTPS POST, then turns Wi-Fi off. BLE keeps running the whole time.

## Charging and full detection (voltage only, no extra wiring)
- **Smoothing:** smooth the voltage over about 1 minute before using it. LED load makes the raw voltage sag.
- **Battery %:** comes from the existing LiPo table in firmware. It's approximate (about ±5%).
- **Charging** (estimated) means the smoothed voltage has risen by 20 mV or more over the last 3 minutes. A battery can't rise on its own while running the cube, so a rise means USB is plugged into the charger.
- **Full** means charging was detected earlier in this charge, AND the smoothed voltage is ≥ 4.15 V, AND it has changed less than 5 mV over 10 minutes (the charger has finished). Turning the cube on when it's already full never counts as full.

## Events the cube sends
| Event | Fires when |
|---|---|
| `low20`, `low15`, `low10`, `low5` | Smoothed % drops to or below that threshold. Each fires once, and re-arms once % climbs 10 points above that threshold (i.e. after charging). |
| `full` | Per the Full rule above. Fires once per charge, and re-arms after the voltage drops below 4.00 V. |
| `heartbeat` | Every 15 minutes while powered on, plus once at boot after Wi-Fi connects, plus 30 s after a new face is accepted (debounced: every face change restarts the 30 s, so a burst of flips sends one heartbeat). The first face after boot doesn't trigger one; the boot heartbeat covers it. |

**If sending fails** (no Wi-Fi), retry every 2 minutes, up to 5 tries for alerts. Heartbeats aren't retried.

**The cube has to be switched ON while charging** to send the `full` alert.

## LED low-battery warning (no Wi-Fi needed)
- **When:** battery ≤ 20% and not charging (estimated as above).
- **What:** every 5 minutes, all LEDs blink pure red (255,0,0, gamma-corrected) three times (250 ms on, 250 ms off), then go back to the activity colour. (It was deep crimson #B0001E, which looked pink on the LEDs. The app can keep #B0001E for its own UI.)
- **Charging:** cancels the warning.

## HTTP endpoint (Lovable app)
`POST {API_BASE}/cube-battery`

**Headers:**
- `Content-Type: application/json`
- `X-Cube-Key: <cube key>`

**Body:**
```json
{ "device": "Cubie-XXXX", "event": "low20", "pct": 19, "mv": 3712, "charging": false, "face": 0, "since": 1765260000, "fw": "1.7.0",
  "pending": 3, "undated": 0, "last_error": null, "net": "Home" }
```

| Field | Meaning |
|---|---|
| `device` | Advertised name, `Cubie-XXXX`. |
| `event` | `low20`, `low15`, `low10`, `low5`, `full` or `heartbeat`. |
| `pct` | Smoothed battery %, or `null` if unknown. For alerts, the value when the alert fired. |
| `mv` | Smoothed battery mV (0 if unknown). |
| `charging` | Estimated charging (see above). |
| `face` | Face up when the POST is sent (0–5), or `null` if no face has been accepted since boot. |
| `since` | Unix epoch seconds when that face was accepted (became up), or `0` if unknown (clock not synced, or no face). |
| `fw` | Firmware version. |
| `test` | Only present, as `true`, on test alerts sent with serial command `F`. The web app should not treat them as real battery warnings. Absent on everything else. |
| `pending` | Since v1.5. Un-acked sessions still stored on the cube, counted after this wake's session upload. Includes the undated ones. |
| `undated` | Since v1.5. Of those, sessions waiting for a clock sync (see v1.4). They can't be uploaded yet. |
| `last_error` | Since v1.5. How the last sync went: `null` if it succeeded, otherwise exactly one of the values below. |
| `net` | Since v1.5. Name (SSID) of the Wi-Fi network used for this POST. |

**`last_error` values:**

| Value | Meaning |
|---|---|
| `null` | The last sync succeeded. |
| `no_wifi` | No saved network was in range (or none is saved). Reported on the next sync that gets through. |
| `bad_key` | The server answered `401` (wrong or missing cube key). |
| `no_internet` | Wi-Fi joined, but the server couldn't be reached (DNS, TLS or connection failure, timeout). |
| `server_error` | The server answered something else that isn't 2xx (5xx, another 4xx), or a `/cube-sessions` 200 without a usable `acked`. |
| `no_clock` | Everything was sent, but NTP failed, so sessions from this boot stay undated for now. |

- **Which sync:** a sync is one Wi-Fi wake. If something already went wrong earlier in the current wake (NTP, the session upload), `last_error` reports that; otherwise it reports how the previous wake ended. So a `no_wifi` (which can't be sent when it happens) shows up on the next wake that gets through, then goes back to `null`.
- **Worst wins** when one wake has several problems: `bad_key`, then `no_internet`, then `server_error`, then `no_clock`.

**Responses:**
- `200 {"ok":true}`: success. Since v1.3 it may also include `"faces"` (see below).
- `401`: bad key.

## Setup on the cube
- **First boot without saved Wi-Fi:** the cube opens a WiFiManager portal called **Cubie-Setup** for 10 minutes. The portal has one extra field, **Cube key**, generated in the web app's settings.
- **Changing settings without wiping (since v1.5):** shake the cube while the eyes face (face 5) has been up for at least 10 s, or send serial `E`. The same portal opens, showing the saved network names. **A blank field keeps the saved value**, so you can add a network without re-entering the key. The key and passwords are never put into the page (the portal's access point is open); their fields just say "saved". The LEDs pulse cyan while the portal is open. Saving triggers a sync straight away, with the usual feedback. Closing the portal or letting it time out changes nothing.
- **Storage:** credentials and the key are saved in NVS and never compiled in.
- **`API_BASE`** is a constant in `src/config.h`, set to the published Lovable URL plus `/api/public`.
- **Command 0x06:** forget Wi-Fi and key, then reboot into the portal.
- **Serial command `W`:** does the same as 0x06. It still wipes everything.
- **Serial command `F`:** sends a test alert (cycling `low20` → `low15` → `low10` → `low5` → `full`) with `"test": true`.
- **Serial command `U`:** forces a Wi-Fi wake right now: the session upload plus a normal `heartbeat` (with `face`, `since` and the health fields). No alert. Same as shaking the cube (see "Gestures and sync feedback").

---

# Wi-Fi session sync + multiple networks (v1.2)

**Goal:** sessions reach the web app through Wi-Fi as well as Bluetooth. Then stats update on any device (including the iPhone) whenever the cube sees a known network, such as home Wi-Fi or the phone's hotspot.

## Saved networks
- **Up to 3 networks.** The setup portal gets extra fields: Wi-Fi 2 name, Wi-Fi 2 password, Wi-Fi 3 name, Wi-Fi 3 password. All are stored in NVS.
- **Connecting:** use WiFiMulti to join whichever saved network is in range (10 s timeout overall).
- **2.4 GHz only:** the ESP32-C3 can't see 5 GHz networks. An iPhone hotspot needs **Maximize Compatibility** turned on.

## Every Wi-Fi wake (heartbeats: every 15 min, 30 s after a face change, at boot; and alerts)
1. **NTP time sync** (`pool.ntp.org`). It counts as a TIME_SYNC, so entries from this boot get real timestamps even if the web app never connected.
2. **Session upload:** if there are un-acked log entries, POST them in batches of up to 50.
3. **Battery POST**, as in v1 (including `face`, `since` and, since v1.5, the health fields). Since v1.5 it comes after the upload, so `pending` and `undated` describe the cube after it.

## Session upload endpoint
`POST {API_BASE}/cube-sessions`

**Headers:**
- `Content-Type: application/json`
- `X-Cube-Key: <cube key>`

**Body:**
```json
{ "device": "Cubie-XXXX", "entries": [ { "seq": 41, "face": 0, "start": 1765260000, "duration": 1520 }, { "seq": 42, "face": 2, "start": 1765262000, "duration": 600, "approx": true } ] }
```

- **`approx`** (since v1.4): present, as `true`, only when the start is estimated (see "Session dating (v1.4)"). Absent means the start is exact.
- **Undated entries** are never uploaded. The cube keeps them until a clock sync dates them.

**Server behaviour:**
- Upsert into `sessions` by (user_id, device_name, seq), the same table the Bluetooth path uses.
- Store `approx` with the session (false when absent).
- Skip entries with start = 0 (older firmware only), but still count them as acknowledged.
- Respond `200 {"ok":true,"acked":<highest seq in this request>}`.

**Cube behaviour:** on 200, delete all entries with seq ≤ acked, the same effect as a BLE ACK (undated entries are never deleted). Both paths can run; the upsert makes duplicates harmless.

**Bad key:** `401`.

---

# Custom face colours (v1.3)

**Goal:** the 5 activity faces (0–4) are customizable in the web app, including the colour their LEDs glow. Face 5 (the googly-eyes face) stays warm white #FFF6E0 and can't be changed.

## Storage on the cube
- **NVS:** the cube stores the colours of faces 0–4 in NVS, so they survive reboots.
- **Defaults:** until something is saved, the cube uses the default colours from the Faces table.
- **Display:** a face glows at its full colour for 250 ms after a flip, then settles at 60%. Brightness (0x05) scales all of it.

## Bluetooth: command 0x07 SET_FACE_COLOR
`[0x07, face u8, r u8, g u8, b u8]` (5 bytes).
- **face** must be 0–4. Other values and other lengths are ignored.
- **Cube behaviour:** saves the colour to NVS, updates the LEDs immediately if that face is up, and gives a short confirm buzz (40 ms).
- **When the web app sends it:** when the user changes a face colour while connected. Each command buzzes, so the app doesn't resend unchanged colours on every connect.

## Wi-Fi: colours in the `/cube-battery` response
The `200` response to `POST {API_BASE}/cube-battery` may include the colours of faces 0–4, in face order:
```json
{ "ok": true, "faces": ["#2D6BFF", "#FF3B30", "#A855F7", "#34D399", "#F4C03C"] }
```
- **Format:** exactly 5 strings, each `#RRGGBB` (hex, either case). Anything else is ignored as a whole.
- **Cube behaviour:** if the colours differ from what's stored, it saves them to NVS and applies them at once (no buzz).
- This is how colours changed in the web app reach the cube without Bluetooth: within 15 minutes (the next heartbeat), or sooner with an alert.

---

# Session dating (v1.4)

**Goal:** no session is lost because the cube didn't know the time, or because it was switched off mid-session.

## Boot counter and undated entries
- **Boot counter:** the cube keeps a counter in NVS and adds 1 on every boot.
- **Undated entry:** a session that closes before the clock is synced in this boot is stored as (boot counter, uptime ms at its start) until it can be dated.
- **Never sent while undated:** undated entries aren't sent live, aren't in a DUMP, aren't uploaded to `/cube-sessions`, and an ACK never deletes them. They stay in flash until they're dated.

## Dating on a clock sync (BLE TIME_SYNC or NTP)
- **This boot:** entries get exact times from the boot epoch (`sync_epoch - uptime`).
- **Earlier boots that never synced:** the cube doesn't know how long it was off between boots, so it estimates. The newest earlier boot is placed so its last session ends at this boot's start epoch. Each older boot ends where the next one starts. Spacing between sessions inside a boot is kept exactly. These entries are flagged **approximate**.
- **Approximate flag:** over BLE, bit 7 of the Log entry's face byte (`face = byte & 0x7F`, `approx = byte & 0x80`). Over Wi-Fi, `"approx": true` on the `/cube-sessions` entry. The web app may show approximate sessions differently (for example "~" before the time). They count in stats like any other session.

## Switched off mid-session
- **Checkpoint:** while a face is up, the cube saves the open session (face, boot counter, start uptime, last-alive uptime) to NVS when a face is accepted, when the session is 10 s, 30 s and 60 s old, then every 2 minutes. So any session that reached the 10 s minimum survives a power cut.
- **Next boot:** the cube logs it as a session lasting until the last checkpoint (so up to 2 minutes are lost at the end). It gets the next seq. If that boot had synced its clock, the entry is dated exactly; otherwise it's undated and dated as above.
- **Short sessions:** the usual 10 s minimum applies.

---

# Gestures and sync feedback (v1.5)

The cube has no button. These are local to the cube; the only wire changes are the health fields above and the portal behaviour in "Setup on the cube".

## Gestures
| Gesture | Action |
|---|---|
| **Shake:** 3 jolts over 2 g within 1.5 s | Sync now: session upload + heartbeat, same as serial `U`. |
| **Shake** while the eyes face (face 5) has been up for at least 10 s | Open the setup portal without wiping anything (blank fields keep the saved values). Same as serial `E`. |

- **Jolt:** acceleration magnitude above 2 g. A single slam that rings counts once.
- **Cooldown:** 2 s after a shake, further jolts are ignored.

## Sync feedback (LEDs + motor)
Shown for syncs you ask for (shake, serial `U`, saving the portal). Automatic syncs (boot, every 15 min, 30 s after a face change, alerts) stay silent; `SYNC_FEEDBACK_ALL` in `config.h` turns feedback on for those too.

| When | LEDs | Motor |
|---|---|---|
| Trying | slow white pulse | none |
| Success (also when only NTP failed: `no_clock`) | green flash | 2 short buzzes |
| No known Wi-Fi in range (`no_wifi`) | amber flash | 1 long buzz |
| Bad cube key, 401 (`bad_key`) | red flash | 3 buzzes |
| Server error, or Wi-Fi without internet (`server_error`, `no_internet`) | purple flash | none |
| Setup portal open | slow cyan pulse | one 150 ms buzz when it opens |

