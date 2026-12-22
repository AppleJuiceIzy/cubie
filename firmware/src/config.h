// Cubie: pins and constants shared by all modules.
#pragma once
#include <Arduino.h>

#define FW_VERSION "1.7.0"

// Battery alerts: POST {API_BASE}/cube-battery. Set to the published Lovable URL + /api/public.
#define API_BASE "https://cubiefocus.lovable.app/api/public"

// ---------------- PINS ----------------
#if defined(BOARD_C3_SUPERMINI)
// ESP32-C3 Super Mini (labels on the board = GPIO numbers)
// Avoid 2, 8, 9 (boot pins; 8 = onboard LED, 9 = BOOT button)
#define PIN_LED  20   // 20 -> 330R -> DIN of the first LED segment
#define PIN_BAT   3   // 3  <- midpoint of 100k/100k divider from battery + (ADC1)
#define PIN_INT   5   // 5  <- MPU-6050 INT (GPIO0-5 can wake from deep sleep)
#define PIN_SDA   6   // 6  -> MPU-6050 SDA
#define PIN_SCL   7   // 7  -> MPU-6050 SCL
#define PIN_VIB  10   // 10 -> 1k -> MOSFET gate (100k gate->GND, motor on drain)
#else
// Seeed XIAO ESP32-S3
#define PIN_LED   1   // D0  -> 330R -> DIN of the first LED segment
#define PIN_BAT   2   // D1  <- midpoint of 100k/100k divider from BAT+ (optional)
#define PIN_INT   4   // D3  <- MPU-6050 INT (motion wake later)
#define PIN_SDA   5   // D4  -> MPU-6050 SDA
#define PIN_SCL   6   // D5  -> MPU-6050 SCL
#define PIN_VIB   7   // D8  -> 1k -> NPN base (motor on collector)
#endif

#define HAS_BAT_DIVIDER 1   // 2x100k divider fitted; set 0 if not

// ---------------- LEDS ----------------
#define FACES 6             // orientations the IMU can detect (always 6)
#define LIT_FACES 5         // faces that actually have LEDs (bottom/base is dark)
#define LEDS_PER_FACE 1     // LEDs on each lit face. Change to 4 if you used 4-LED pieces
#define NUM_LEDS (LIT_FACES * LEDS_PER_FACE)
#define BRIGHTNESS 90       // 0-255. ~35%: colours are now full-saturation, so this stays modest on battery

// Face index = which side points UP: +X, -X, +Y, -Y, +Z, -Z
extern const char *FACE_NAMES[FACES];
extern const char *FACE_ACTIVITIES[FACES];
// Which LED piece (0 = first in the chain) sits on each face. -1 = no LEDs on that face.
extern const int FACE_TO_SEG[FACES];
extern uint32_t FACE_COLORS[FACES];
// OLED drawing rotation (Adafruit GFX 0-3) when faces 0-3 are up, so the eyes stay
// upright on whichever side the cube rests. Face 4 up = screen down (off); face 5 up
// = screen to the ceiling (keeps the last rotation). Correct after assembly with 'o'.
extern const int OLED_ROT_FOR_FACE[4];   // faces 0-4 customizable (facecolors.cpp), 5 fixed

// ---------------- FACE / SESSION LOGIC ----------------
#define FACE_STABLE_MS      400    // a face must stay up this long before it's accepted
#define MIN_SESSION_US      10000000LL  // sessions under 10 s are not logged
#define LOG_CAPACITY        200    // NVS ring buffer size
#define CHECKPOINT_MS       120000 // save the open session to NVS this often (after early ones at 10/30/60 s)

// ---------------- IMU / FILTER ----------------
#define IMU_PERIOD_US       5000   // 200 Hz sampling

// IMU mounting correction: cube = IMU_MOUNT * raw, applied to accel AND gyro right after
// reading, before face detection, gyro calibration and the Madgwick filter. Everything
// else (faces, quaternion, web app) uses cube axes. Must be a proper rotation (checked at
// compile time). The MPU-6050's raw -X points out of the eyes side, which must be cube -Z
// (face 5). This is -90 deg about Y: cube = (-z, y, x). Raw +X -> +Z, raw +Z -> -X, Y unchanged.
#define IMU_MOUNT { { 0, 0, -1 }, \
                    { 0, 1,  0 }, \
                    { 1, 0,  0 } }
#define MADGWICK_BETA       0.05f

// ---------------- BLE timing ----------------
#define ORIENT_PERIOD_MS    33     // ~30 Hz
#define STATE_REFRESH_MS    1000   // refresh readable State value
#define STATE_NOTIFY_MS     5000   // periodic State notify
#define DUMP_PERIOD_MS      20     // gap between DUMP notifications

// ---------------- BATTERY ALERTS (PROTOCOL.md "Battery alerts v1") ----------------
#define BAT_SAMPLE_MS        1000    // one battery reading per second
#define BAT_SMOOTH_SAMPLES   60      // ~1 minute moving average
#define BAT_HIST_PERIOD_S    10      // smoothed voltage saved every 10 s for trends
#define BAT_CHARGE_WINDOW_S  180     // charging = rise of >= 20 mV over 3 min
#define BAT_CHARGE_RISE_MV   20
#define BAT_FULL_WINDOW_S    600     // full = < 5 mV change over 10 min, >= 4.15 V
#define BAT_FULL_FLAT_MV     5
#define BAT_FULL_MIN_MV      4150
#define BAT_FULL_REARM_MV    4000
#define BAT_LOW_REARM_PCT    10      // low alerts re-arm 10 points above their threshold
#define BAT_WARN_PCT         20      // red LED warning at or below this
#define BAT_WARN_PERIOD_MS   300000UL  // every 5 min

#define HEARTBEAT_PERIOD_MS  900000UL  // 15 min
#define FACE_WAKE_DELAY_MS   30000UL   // heartbeat 30 s after a face change (debounced)
#define ALERT_RETRY_MS       120000UL  // 2 min
#define ALERT_MAX_TRIES      5
#define WIFI_CONNECT_MS      10000
#define PORTAL_NAME          "Cubie-Setup"
#define PORTAL_TIMEOUT_S     600       // 10 min
#define WIFI_TX_POWER        WIFI_POWER_8_5dBm   // C3 Super Mini fix (used where WiFi.h is included)

// ---------------- WI-FI SESSION SYNC (PROTOCOL.md v1.2) ----------------
#define WIFI_MAX_NETWORKS    3
#define NTP_SERVER           "pool.ntp.org"
#define NTP_TIMEOUT_MS       5000
#define SESSION_BATCH        50       // entries per POST /cube-sessions

// ---------------- OLED (SSD1306 128x64 on face 5, shared I2C bus) ----------------
#define OLED_ADDR            0x3C
#define OLED_W               128
#define OLED_H               64
#define OLED_CONTRAST        0x8F      // normal
#define OLED_CONTRAST_DIM    0x01      // after 2 min without motion
#define OLED_DIM_AFTER_MS    120000UL
#define OLED_FRAME_MS        60        // ~16 fps
#define OLED_CHUNK_US        1000      // worst-case time for one 32-byte chunk at 400 kHz
#define OLED_HAPPY_MS        1200      // happy eyes after a flip
#define OLED_BATTERY_MS      3000      // battery % in the corner after a flip
#define OLED_SLEEPY_PCT      20        // sleepy eyes below this battery %
#define OLED_SLEEPY_LID      0.45f     // how far the lids droop when sleepy
#define OLED_PEEK_LID        0.5f      // face 5 up: lazy half-open peeks between closed-eye rests

// Face 5 (the eyes face) up: warm white at this fraction of the normal level, no pop, no buzz.
#define FACE5_LED_LEVEL      0.25f
#define OLED_MOTION_DPS      20.0f     // gyro rate that counts as "being handled"

// ---------------- GESTURES ----------------
#define SHAKE_G             2.0f   // a jolt: |a| above this (g; accel range is +-4 g)
#define SHAKE_REARM_G       1.5f   // ...and it counts again once |a| falls below this
#define SHAKE_MIN_GAP_MS    80     // one slam's ringing counts as one jolt
#define SHAKE_JOLTS         3      // jolts that make a shake
#define SHAKE_WINDOW_MS     1500   // ...all within this
#define SHAKE_COOLDOWN_MS   2000   // ignore jolts after a shake
#define PORTAL_FACE_MS      10000  // shake with face 5 up at least this long = setup portal (keeps everything)

// ---------------- SYNC FEEDBACK ----------------
// 0: LED + buzz feedback only for syncs you ask for (shake, serial U, after the portal saves).
// 1: also for the automatic ones (boot, every 15 min, 30 s after a face change, alerts).
#define SYNC_FEEDBACK_ALL   0
#define SYNC_PULSE_RGB      0xFFFFFF  // slow pulse while a sync is trying
#define SYNC_OK_RGB         0x00FF00  // green + 2 short buzzes
#define SYNC_NO_WIFI_RGB    0xFF8C00  // amber + 1 long buzz: no known Wi-Fi in range
#define SYNC_BAD_KEY_RGB    0xFF0000  // red + 3 buzzes: 401
#define SYNC_SERVER_RGB     0xB000FF  // purple: server error, or Wi-Fi without internet
#define SYNC_FLASH_MS       1200
#define PORTAL_PULSE_RGB    0x00E0FF  // cyan pulse while the setup portal is open

