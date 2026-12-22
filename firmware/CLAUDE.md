# Cubie firmware

A desk cube you flip to set what you're doing. An IMU detects which face points up, the LEDs glow that face's colour, and a vibration motor buzzes on every flip. This is a sponsored Lovable build video, due Dec 14. The Lovable web dashboard is being built alongside the firmware.

## Repo layout
This folder (`firmware/`) is the PlatformIO project: run `pio` commands from here. The repo root also has `hardware/` (BOM, wiring), `docs/` (build guide, images) and the public `README.md`. The repo is public: never commit Wi-Fi names, passwords, cube keys, tokens or personal emails.

## Current stage
- **Hardware tests pass** (Dec 8).
- **Next:** firmware v1. BLE live orientation and session log for the Lovable web app, exactly as specified in `PROTOCOL.md`. That file is the contract with the web app; never change it on one side only.
- **After that:** battery alerts v1 (the second half of `PROTOCOL.md`). On-demand Wi-Fi POSTs and the red LED low-battery warning. Charging and full are detected from battery voltage only; there's no charger sense wire.
- **Then:** Wi-Fi session sync + multiple networks v1.2 (end of `PROTOCOL.md`). Up to 3 saved networks, NTP time sync, and sessions uploaded over Wi-Fi.
- **Memory:** NimBLE, Wi-Fi, TLS and WiFiManager together are large. Use `board_build.partitions = huge_app.csv` if the app doesn't fit.

## Hardware
- **MCU:** ESP32-C3 Super Mini. PlatformIO env `c3_supermini` (board `esp32-c3-devkitm-1`, DIO flash, USB CDC on boot).
- **IMU:** MPU-6050 (GY-521 board) on I2C. It may be a clone (WHO_AM_I 0x70/0x72/0x98); the registers used are the same.
- **IMU mounting:** the board sits rotated in the cube. `IMU_MOUNT` in `config.h` rotates the raw accel and gyro vectors into cube axes inside `imuRead()`, before face detection, gyro calibration and the Madgwick filter. Everything downstream (faces, the quaternion, the web app's 3D cube) uses cube axes. The current matrix is -90° about Y, cube = (-z, y, x), so raw -X (the eyes/OLED side) becomes cube -Z (face 5). It must stay a proper rotation (orthonormal, determinant +1); a `static_assert` rejects anything else.
- **LEDs:** WS2812B, **5 single LEDs** (one per face) chained in order 0–4. The -Z face has no LED; it's the googly-eyes face in the app.
- **OLED:** 0.96" SSD1306 128x64, I2C address 0x3C, mounted on face 5 (-Z). Shares the MPU-6050's I2C bus (GPIO 6/7). Shows animated googly eyes (`oled.cpp`).
- **Motor:** coin vibration motor, low-side switched by an IRLB8721 MOSFET. GPIO HIGH = buzz.
- **Power:**
  - 1200 mAh LiPo → Adafruit Micro-LiPo USB-C charger (500 mA) → slide switch → C3 5V pin.
  - The LED strip + is on the switched battery line.
- **Battery sense:** a 100k/100k divider from the charger's BAT pin, taken *before* the switch, to GPIO 3. Firmware multiplies the reading by 2.

## Pins (C3 Super Mini; the GPIO number is printed on the board)
| GPIO | Use |
|---|---|
| 20 | LED data (through 330 Ω) |
| 3 | Battery divider midpoint (ADC1) |
| 5 | MPU-6050 INT |
| 6 | I2C SDA (MPU-6050 + OLED) |
| 7 | I2C SCL (MPU-6050 + OLED) |
| 10 | MOSFET gate (through 1k, 100k pulldown to GND) |

Never use GPIO 2, 8 or 9 (boot strapping pins; 8 is the onboard LED, 9 is BOOT). Analog reads only work on GPIO 0–4 (ADC1). If any pin changes, update this table, `hardware/wiring.md` and the wiring table in the root `README.md` in the same edit.

## Faces
- **Detection:** `faceUp()` returns 0–5 for +X, -X, +Y, -Y, +Z, -Z. A face must stay up for 400 ms before it's accepted.
- **Default meanings, in that order:** study (blue), gym (red), edit (purple), break (green), social (gold). Faces 0–4 are customizable from the web app, and their LED colours are stored in NVS (`facecolors.cpp`, PROTOCOL.md v1.3). Face 5 (-Z) is the cube's "face" (googly eyes in the app) and isn't an activity. It has no LED but carries the OLED. When it's up (the calm face): all LEDs a steady, low warm white (`FACE5_LED_LEVEL`, 25% of the normal level, no pop), no buzz, and the OLED shows a relaxed face.
- **LED mapping:** `FACE_TO_SEG` maps each face to its LED in the chain (-1 means no LED). It must be corrected after assembly using the `l` command. Re-check it after any `IMU_MOUNT` change, since that renumbers the physical sides.
- **OLED eyes:** blinks and glances, happy eyes on every flip (except onto face 5), sleepy eyes below 20% battery, a relaxed face while face 5 is up (closed, breathing eyes with a drifting "z" and a lazy half-open peek every 8–14 s), battery % in a corner for 3 s after a flip. Burn-in protection: something always moves (glances, blinks, a slow ±2 px drift), contrast drops after 2 min without motion, and the screen is off whenever face 5 points down (face 4 up).
- **OLED rotation:** `OLED_ROT_FOR_FACE` picks the drawing rotation for faces 0–3 so the eyes stay upright on whichever side the cube rests. The default is a guess; correct it after assembly (rest the cube on each side, use `o`).
- **LED colours:** every face colour goes through `ledColor()` (`hw.cpp`): keep the hue, force saturation and value to max (`ColorHSV(hue, 255, 255)`), then `gamma32()`. That's for the pop after a flip and the settled 60% state alike. Near-whites (saturation < 25%, like face 5's warm white) stay white instead of turning a hue. The low-battery warning is pure red (255,0,0) through `gamma32()`. Overall brightness comes only from `setBrightness`; colours only carry relative levels (settled 60%, face 5 at 25%). Use `P` to compare them.
- **Brightness:** `BRIGHTNESS` 90 (about 35%). Keep it there on battery.

## Session log
- **Dating (PROTOCOL.md v1.4):** sessions closed before a clock sync are stored undated as boot counter + uptime ms (`sessionlog.cpp`). A TIME_SYNC (BLE or NTP) dates this boot's entries exactly and stacks earlier boots' entries back-to-back ending at this boot's start, flagged approximate. Undated entries are never sent live, DUMPed, uploaded or deleted by an ACK. They're always the newest entries in the log, and the code relies on that.
- **Power-cut recovery:** the open session is checkpointed to NVS when a face is accepted, at 10 s, 30 s and 60 s, then every 2 min (`CHECKPOINT_MS`). The next boot logs it as lasting until the last checkpoint, so any session that reached 10 s survives.

## Gestures and sync feedback (PROTOCOL.md v1.5)
- **Shake** (3 jolts over 2 g within 1.5 s, `gesture.cpp`): sync now, same as `U`.
- **Shake with face 5 up for at least 10 s:** setup portal that keeps everything (same as `E`). Saved network names are shown, blank fields keep the saved value, and the key and passwords are never put into the page. `W` still wipes everything.
- **Feedback** for syncs you ask for (`SYNC_FEEDBACK_ALL` in `config.h` adds automatic ones): white pulse while trying, then green + 2 buzzes (OK), amber + 1 long buzz (no Wi-Fi), red + 3 buzzes (401), purple (server error or no internet). Cyan pulse while the portal is open.
- **Health in every `/cube-battery` POST:** `pending`, `undated`, `last_error` (null, `no_wifi`, `bad_key`, `no_internet`, `server_error`, `no_clock`), `net`.

## Build, flash, test
- **Build:** `pio run`
- **Flash:** `pio run -t upload`. If the port isn't found, hold BOOT while plugging in USB, then upload.
- **Serial monitor:** `pio device monitor` (115200 baud).
- **Host tests:** `hosttest/run.sh` (no hardware). It covers offline sessions reaching `/cube-sessions` through a mock server written from PROTOCOL.md, the `/cube-battery` JSON, and shake detection. Run it after touching `sessionlog`, `sessionsync` or `gesture`.
- **Serial commands:**
  - `w`: sensor ID and OLED status
  - `l`: LED test
  - `v`: buzz
  - `b`: battery voltage and % (raw and smoothed), estimated charging, voltage trends, alert state, Wi-Fi status
  - `s`: accelerometer stream (cube axes, after `IMU_MOUNT`)
  - `i`: motion interrupt test
  - `q`: quaternion print (10 Hz)
  - `g`: stored session log (dated / approximate / undated), boot counter, next seq, clock synced or not
  - `F`: send a test battery alert (`"test": true` in the POST), cycling low20 → low15 → low10 → low5 → full
  - `U`: sync now (session upload + heartbeat with face/since/health), with LED and buzz feedback. Same as a shake
  - `E`: setup portal keeping everything saved (blank fields = keep). Same as a shake with face 5 up for at least 10 s
  - `R`: play the red low-battery warning once
  - `W`: forget Wi-Fi networks and cube key, reboot into the setup portal
  - `c`: print the current face colours
  - `P`: show each face colour on the LEDs for 1.5 s in turn (settled 60% look), printing the LED values
  - `o`: OLED status (on/off, dimmed, rotation, fps, I2C time per chunk), play the flip reaction, and the longest gap between IMU reads since the last `o`
- **Safety:** flash with the battery switch OFF. On this board, USB 5V connects straight to the 5V pin and would otherwise back-feed the LiPo.

## Rules for changes
- All I2C (MPU-6050 and OLED) happens on the loop task (`setup()`/`loop()`). Wire isn't thread-safe: never touch it from the Wi-Fi task or BLE callbacks. The OLED sends only changed 32-byte chunks in the time left before the next IMU read, so a frame never stalls the 200 Hz sampling.
- Always run `pio run` and fix every error before saying a change is done.
- Keep the serial test commands working in all future firmware. They're the quickest way to debug hardware.
- Wi-Fi credentials and device tokens go in `src/secrets.h`, which is gitignored. Never hard-code them in committed files.
- Battery percentage is only meaningful on battery power, not while charging.
