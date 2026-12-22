# Building a Cubie™

About an evening of soldering, then ten minutes of setup. You'll need the parts in [hardware/BOM.md](../hardware/BOM.md), a soldering iron, a USB-C cable and a computer.

<!-- Photo: docs/images/build-inside.jpg (the electronics laid out before closing the cube) -->

## 1. Solder

Follow [hardware/wiring.md](../hardware/wiring.md). In short:

- **LEDs:** one WS2812B on each of faces 0–4, chained 0 → 4. GPIO 20 → 330 Ω → the first LED's DIN.
- **Sensors:** MPU-6050 and the OLED share I2C on GPIO 6 (SDA) and 7 (SCL). MPU INT → GPIO 5. The OLED goes on face 5, the eyes face.
- **Motor:** low-side through the IRLB8721. GPIO 10 → 1 kΩ → gate, 100 kΩ gate → GND, with the 1N5817 across the motor.
- **Power:** LiPo → Micro-LiPo charger → slide switch → C3 5V pin. LED + on the switched line.
- **Battery sense:** 100k/100k divider from the charger's BAT pin (before the switch) to GPIO 3.

Don't use GPIO 2, 8 or 9.

## 2. Flash the firmware

1. Install [PlatformIO](https://platformio.org/install) (the VS Code extension or the `pio` command line).
2. **Turn the cube's battery switch OFF.** USB would otherwise back-feed the LiPo.
3. Plug the C3 in over USB-C and run:
   ```sh
   cd firmware
   pio run -t upload
   pio device monitor      # 115200 baud
   ```
4. If the port isn't found, hold **BOOT** while plugging in USB, then upload again.

You should see `=== CUBIE firmware 1.7.0 ===` and the IMU being found. If the LEDs go red at boot, the MPU-6050 isn't answering: check SDA, SCL, 3V3 and GND.

## 3. Calibrate (once, after assembly)

Every cube is assembled a little differently, so check two things over the serial monitor:

- **Which LED is on which face:** send `l`. It lights each LED in turn, then each face's LED. If a face lights the wrong LED, fix `FACE_TO_SEG` in `firmware/src/main.cpp` and re-flash.
- **Eyes upright:** rest the cube on each side and send `o`. If the eyes are sideways or upside down on a face, fix `OLED_ROT_FOR_FACE` in `firmware/src/main.cpp`.

## 4. Connect it to Wi-Fi

1. Turn the cube on. With nothing saved, it opens a Wi-Fi network called **Cubie-Setup** for 10 minutes.
2. Join **Cubie-Setup** from your phone. The setup page opens (if it doesn't, go to `192.168.4.1`).
3. Pick your Wi-Fi and enter its password. **2.4 GHz only:** the ESP32-C3 can't see 5 GHz networks. On an iPhone hotspot, turn on **Maximize Compatibility**.
4. Optionally add up to two more networks (for example your phone's hotspot).

<!-- Screenshot: docs/images/setup-portal.png -->

## 5. Get your Cube key

1. Sign in at **[cubiefocus.lovable.app](https://cubiefocus.lovable.app)**. It's free for builders.
2. Generate a **Cube key** in the app's settings.
3. Paste it into the **Cube key** field on the setup page and save.

The cube syncs straight away. A green flash and two short buzzes mean it worked. Your Wi-Fi details and key are stored only on the cube itself, never in the code.

**Changing settings later:** put the eyes face up, wait 10 seconds, then shake the cube. The same setup page opens with everything kept; leave a field blank to keep what's saved.

## 6. Battery alerts on your phone

Install the **[ntfy](https://ntfy.sh)** app on your phone, then follow the alert setup in the web app's settings. When the battery runs low (20%, 15%, 10%, 5%) or finishes charging, the cube tells the web app over Wi-Fi, and you get a notification.

## 7. Flip it

Flip a face up. The LEDs glow that face's colour and the cube buzzes. You're tracking. See "Using it" in the [README](../README.md).
