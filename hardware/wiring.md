# Cubie™ wiring

Pin numbers are the GPIO numbers printed on the ESP32-C3 Super Mini. They match `firmware/src/config.h`.

## ESP32-C3 Super Mini pins

| GPIO | Connects to |
|---|---|
| 20 | LED data: GPIO 20 → 330 Ω → DIN of the first WS2812B |
| 3 | Battery divider midpoint (ADC1) |
| 5 | MPU-6050 INT |
| 6 | I2C SDA: MPU-6050 SDA **and** OLED SDA |
| 7 | I2C SCL: MPU-6050 SCL **and** OLED SCL |
| 10 | MOSFET gate: GPIO 10 → 1 kΩ → IRLB8721 gate, with 100 kΩ from gate to GND |

**Never use GPIO 2, 8 or 9.** They're boot strapping pins (8 is the onboard LED, 9 is BOOT). Analog reads only work on GPIO 0–4.

## Power

```
1200 mAh LiPo ──► Adafruit Micro-LiPo charger (BAT) ──► slide switch ──► C3 5V pin
                                     │                         │
                                     │                         └──► LED strip +
                                     └──► 100k ──┬── 100k ──► GND
                                                 └──► GPIO 3
```

- **Switched battery line:** after the slide switch. It feeds the C3's 5V pin and the LED strip's +.
- **Battery sense:** a 100k/100k divider from the charger's BAT pin, taken **before** the switch, so the cube can still read the battery. The midpoint goes to GPIO 3, and the firmware multiplies the reading by 2.
- **Common ground:** every GND (C3, charger, LEDs, MPU-6050, OLED, MOSFET source, divider) connects together.

## Parts

| Part | Wiring |
|---|---|
| WS2812B × 5 | Chained DOUT → DIN in order 0 → 4. + to the switched battery line, GND to ground. The first LED's DIN comes from GPIO 20 through 330 Ω. |
| MPU-6050 (GY-521) | VCC → 3V3, GND → GND, SDA → GPIO 6, SCL → GPIO 7, INT → GPIO 5. |
| SSD1306 OLED | SDA → GPIO 6, SCL → GPIO 7 (same bus as the MPU-6050), GND → GND, VCC → 3V3 (see the note below). Mounted on face 5, the eyes face. |
| IRLB8721 | Source → GND. Drain → motor −. Gate → 1 kΩ → GPIO 10, plus 100 kΩ gate → GND. GPIO HIGH = buzz. |
| Coin motor | − → MOSFET drain, + → supply (see the note below). |
| 1N5817 | Across the motor: stripe (cathode) to motor +, other end (anode) to motor − / drain. |

> **Not in the firmware notes:** the OLED's VCC pin, where the motor's + connects, and the 1N5817's placement aren't recorded in `firmware/CLAUDE.md`. The table shows the usual way to wire them (3V3 for the OLED, the switched battery line for the motor, the diode reverse-biased across the motor). Check them against your own build.

## After assembly

The firmware's face-to-LED map and the OLED's rotation are guesses until you check them on your cube. See "Calibrate" in [docs/BUILD.md](../docs/BUILD.md).

## Safety

**Flash with the battery switch OFF.** On this board, USB 5V connects straight to the 5V pin. With the switch on, it would back-feed the LiPo.
