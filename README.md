# Cubie™: flip it to track your time

A little desk cube with googly eyes. Flip the side for what you're doing up, and it keeps track of your time for you.

<!-- ![Flipping Cubie between faces](docs/images/cubie-flip.gif) -->
> 🎬 *GIF coming soon: Cubie flipping between faces (`docs/images/cubie-flip.gif`).*

## How it works

1. **Flip a face up**: study, gym, edit, break or social.
2. **Cubie answers**: the LEDs glow that face's colour, the motor buzzes, and the eyes look happy.
3. **Sessions sync**: over Bluetooth when the web app is open, or over Wi-Fi whenever the cube sees a network it knows.
4. **See your stats** in the watercolour journal at **[cubiefocus.lovable.app](https://cubiefocus.lovable.app)**.

Builders use that hosted app for free. The web app's code isn't in this repo; this repo is the cube: firmware, hardware and build guide.

<!-- ![The watercolour journal](docs/images/journal.png) -->

## Features

- **5 customizable activity faces** plus the **googly-eyes face**: an OLED with eyes that blink, glance around, look happy on every flip and get sleepy when the battery is low.
- **Offline logging**: sessions are saved on the cube and sync later, even after it's been switched off mid-session.
- **Battery alerts to your phone** with [ntfy](https://ntfy.sh): low battery and fully charged.
- **Shake gestures**: shake to sync now, or shake with the eyes face up to change Wi-Fi settings.
- **Colours editable from the website**: change a face's colour in the app and the cube's LEDs follow.

## Parts

Full list with notes: **[hardware/BOM.md](hardware/BOM.md)**

- ESP32-C3 Super Mini
- MPU-6050 (GY-521 board)
- SSD1306 0.96" I2C OLED (the eyes)
- 5 × WS2812B LEDs
- IRLB8721 MOSFET + coin vibration motor + 1N5817 diode
- Adafruit Micro-LiPo charger (USB-C) + 1200 mAh LiPo
- Slide switch
- 100k/100k battery divider, plus 330 Ω, 1 kΩ and 100 kΩ resistors

## Wiring

Full details and power diagram: **[hardware/wiring.md](hardware/wiring.md)**

| C3 GPIO | Connects to |
|---|---|
| 20 | LED data (through 330 Ω) |
| 3 | Battery divider midpoint |
| 5 | MPU-6050 INT |
| 6 | I2C SDA (MPU-6050 + OLED) |
| 7 | I2C SCL (MPU-6050 + OLED) |
| 10 | MOSFET gate (through 1 kΩ, 100 kΩ pull-down to GND) |

Never use GPIO 2, 8 or 9 (boot pins).

## Build it

Step by step: **[docs/BUILD.md](docs/BUILD.md)**

1. **Solder** it together following the wiring.
2. **Flash** the firmware with PlatformIO: `cd firmware && pio run -t upload` (battery switch OFF).
3. **First boot** opens a Wi-Fi network called **Cubie-Setup**. Join it from your phone and pick your Wi-Fi.
4. **Sign in** at [cubiefocus.lovable.app](https://cubiefocus.lovable.app), generate a **Cube key**, and enter it on the setup page.
5. **Install ntfy** on your phone for battery alerts.

## Using it

<!-- ![Cubie from a few angles](docs/images/cubie-faces.jpg) -->

### Faces

| Face | Default | Colour |
|---|---|---|
| 0 | study | blue |
| 1 | gym | red |
| 2 | edit | purple |
| 3 | break | green |
| 4 | social | gold |
| 5 | the eyes face | soft warm white, no buzz: the "resting" face |

Faces 0–4 can be renamed and recoloured in the web app. A face counts once it's been up for 400 ms, and sessions shorter than 10 s aren't logged.

### Shake controls

| Do this | What happens |
|---|---|
| **Shake** (3 quick jolts) | Sync now. |
| **Shake** with the eyes face up for 10 s or more | Open the **Cubie-Setup** page to add a network or change the key. Leave a field blank to keep what's saved. |

### What the lights and buzzes mean

| You see / feel | Meaning |
|---|---|
| Face colour + one buzz | New face accepted. |
| Soft warm white, no buzz | The eyes face is up. |
| Two short buzzes on their own | The web app connected over Bluetooth. |
| Slow white pulse | Syncing. |
| Green flash + 2 short buzzes | Sync worked. |
| Amber flash + 1 long buzz | No known Wi-Fi in range. |
| Red flash + 3 buzzes | Bad Cube key. |
| Purple flash | Server error, or Wi-Fi with no internet. |
| Slow cyan pulse | The setup page is open. |
| Red blinks ×3, every 5 min | Battery at 20% or below: charge me. |
| Solid red at power-on | The motion sensor isn't answering (check its wiring). |

### Serial commands

Open `pio device monitor` (115200 baud) and type a letter:

| Key | Does |
|---|---|
| `w` | Sensor ID and OLED status |
| `l` | LED test |
| `v` | Buzz |
| `b` | Battery, charging estimate, alert state, Wi-Fi status |
| `s` | Accelerometer stream |
| `i` | Motion interrupt test |
| `q` | Orientation (quaternion) print |
| `g` | Stored session log |
| `F` | Send a test battery alert |
| `U` | Sync now (same as a shake) |
| `E` | Setup page, keeping everything saved (same as a shake with the eyes up) |
| `R` | Play the red low-battery warning |
| `W` | Forget all Wi-Fi networks and the key, then reopen setup |
| `c` | Print the face colours |
| `P` | Show each face colour in turn |
| `o` | OLED status and a happy-eyes test |

### Troubleshooting

- **Red flash + 3 buzzes (bad Cube key):** generate a new key in the web app. Then put the eyes face up for 10 s, shake, and paste the key into the setup page. Your Wi-Fi stays saved.
- **Amber flash, or it never joins your Wi-Fi:** the ESP32-C3 only does **2.4 GHz**, so it can't see 5 GHz networks. On an iPhone hotspot, turn on **Maximize Compatibility**.
- **Flashing:** always flash with the **battery switch OFF**. USB connects straight to the 5V pin and would back-feed the LiPo. If the port isn't found, hold **BOOT** while plugging in.
- **Wrong LED lights up, or the eyes are sideways:** run the one-time calibration in [docs/BUILD.md](docs/BUILD.md#3-calibrate-once-after-assembly).

## For developers

- [`firmware/PROTOCOL.md`](firmware/PROTOCOL.md): the Bluetooth and Wi-Fi protocol between the cube and the web app.
- [`firmware/hosttest/run.sh`](firmware/hosttest/run.sh): tests for the session log, sync and gestures that run on your computer, no hardware needed.

## Built with Lovable

The Cubie web app and watercolour journal were built with [Lovable](https://lovable.dev).

## License & commercial use
Cubie™ © 2026 Izyan Ali.

- Code (firmware/): PolyForm Noncommercial 1.0.0 — see LICENSE.
- Build guide, wiring, CAD/STL files and Cubie artwork: CC BY-NC-SA 4.0 — see LICENSE-hardware.

You're welcome to build, modify and share Cubie for personal and educational use. Selling Cubie, kits, products or services based on this code, these files or the Cubie name/character requires a commercial license. Get in touch: YOUR@EMAIL.com

Third-party libraries keep their own licenses.
