# Cubie™ parts list

Everything you need for one cube. The pins and part values match the firmware's notes (`firmware/CLAUDE.md`), so stick to these unless you also change the firmware.

| Qty | Part | Notes |
|---|---|---|
| 1 | **ESP32-C3 Super Mini** | The brain. Bluetooth + Wi-Fi, USB-C for flashing. |
| 1 | **MPU-6050** (GY-521 board) | Accelerometer + gyro that works out which face is up. Clones (WHO_AM_I 0x70/0x72/0x98) work too. |
| 1 | **SSD1306 OLED**, 0.96", 128×64, I2C (address 0x3C) | The googly eyes, on face 5. Shares the I2C bus with the MPU-6050. |
| 5 | **WS2812B** single addressable LEDs | One per activity face (faces 0–4), chained 0 → 4. Face 5 has no LED. |
| 1 | 330 Ω resistor | In series with the LED data line. |
| 1 | **IRLB8721** N-channel MOSFET | Low-side switch for the motor. |
| 1 | 1 kΩ resistor | MOSFET gate resistor. |
| 3 | 100 kΩ resistors | 1 × gate pull-down, 2 × battery divider. |
| 1 | **Coin vibration motor** | The buzz on every flip. |
| 1 | **1N5817** Schottky diode | Flyback diode across the motor. |
| 1 | **Adafruit Micro-LiPo charger**, USB-C (500 mA) | Charges the LiPo. |
| 1 | **1200 mAh LiPo** (3.7 V, 1 cell) | Battery. |
| 1 | Slide switch | Main power on/off. |
| — | Hook-up wire, solder, heat-shrink | |
| 1 | Cube enclosure | Your own design. No CAD/STL files are in this repo yet. |

See [wiring.md](wiring.md) for how it all connects.
