// =====================================================================
//  CUBIE firmware 1.7.0
//  ESP32-C3 Super Mini (or XIAO ESP32-S3) + MPU-6050 (GY-521)
//  + 5 lit faces of WS2812B (the -Z face has no LEDs)
//  + coin vibration motor (IRLB8721 MOSFET) + LiPo + 100k/100k battery divider
//
//  What it does:
//    - Works out which face is UP (accel, 400 ms stable), lights it, buzzes on flips
//    - Fuses gyro + accel (Madgwick) into an orientation quaternion
//    - Logs focus sessions to flash and serves everything over BLE (PROTOCOL.md)
//    - Session dating: boot counter + uptime until a clock sync, power-cut checkpoints (v1.4)
//    - Battery alerts: voltage-only charging/full estimate, on-demand Wi-Fi POSTs,
//      red LED low-battery warning (PROTOCOL.md "Battery alerts v1")
//    - Wi-Fi session sync: up to 3 networks, NTP on every wake, sessions to /cube-sessions (v1.2)
//    - OLED on face 5: animated googly eyes (blinks, glances, happy on flips, sleepy on low battery)
//    - Gestures: shake = sync now; shake with face 5 up >= 10 s = setup portal (keeps everything)
//
//  Serial commands (115200):
//    l = LED chain test (each LED, then each face)    v = buzz
//    b = battery (raw, smoothed, charging estimate, trend)    w = sensor ID
//    s = toggle live accel stream    i = toggle motion-interrupt test
//    q = toggle quaternion print (10 Hz)    g = session log (dated/approx/undated) + boot # + next seq
//    F = send a test alert (low20 -> low15 -> low10 -> low5 -> full, "test": true)
//    U = sync now, with LED/buzz feedback (same as a shake)
//    E = setup portal keeping everything saved (same as a shake with face 5 up >= 10 s)
//    R = play the red warning once       W = forget Wi-Fi + key, reboot into portal
//    c = print the current face colours    o = OLED status + play the flip reaction
//    P = show each face colour on the LEDs for 1.5 s in turn
// =====================================================================
#include <Arduino.h>
#include <esp_timer.h>
#include "config.h"
#include "hw.h"
#include "imu.h"
#include "sessionlog.h"
#include "ble.h"
#include "battery.h"
#include "net.h"
#include "facecolors.h"
#include "oled.h"
#include "gesture.h"

const char *FACE_NAMES[FACES] = {"+X", "-X", "+Y", "-Y", "+Z", "-Z"};
// Face 5 is the cube's own "face" (googly eyes in the app), not an activity.
const char *FACE_ACTIVITIES[FACES] = {"study", "gym", "edit", "break", "social", "face"};
// Assumes -Z is the dark base. After assembly, run 'l' and fix this to match your cube.
const int FACE_TO_SEG[FACES] = {0, 1, 2, 3, 4, -1};
// FACE_COLORS (defaults, NVS storage, web-app updates) lives in facecolors.cpp.
// Guess: panel top towards +X. After assembly, rest the cube on each side and fix any face
// whose eyes aren't upright (0 = as mounted, 1 = 90 deg CW, 2 = 180, 3 = 270).
const int OLED_ROT_FOR_FACE[4] = {0, 2, 1, 3};

// ---------------- STATE ----------------
int currentFace = -1, candidate = -1;
unsigned long candidateSince = 0, popUntil = 0, lastPrint = 0;
int64_t faceSinceUs = 0;                 // when currentFace was accepted (session start)
static portMUX_TYPE faceMux = portMUX_INITIALIZER_UNLOCKED;   // currentFace/faceSinceUs for the Wi-Fi task
unsigned long faceWakeAt = 0;            // debounced heartbeat after a face change (0 = none)

void cubeFaceStatus(int &face, int64_t &sinceUs) {
  portENTER_CRITICAL(&faceMux);
  face = currentFace;
  sinceUs = faceSinceUs;
  portEXIT_CRITICAL(&faceMux);
}
bool streamAccel = false, intTest = false, printQuat = false;
bool cubeMoving = false;                 // being handled (gyro or face not settled): wakes the OLED
static uint32_t lastSampleUs = 0;        // last IMU read; the OLED only uses I2C between reads
static uint32_t imuGapMaxUs = 0;         // longest gap between IMU reads (shown by 'o')
bool stateDirty = false;                 // notify State on the next pass (face changed)

// DUMP in progress: notify entries with dumpNext <= seq < dumpEnd, 20 ms apart
bool dumpActive = false;
uint32_t dumpNext = 0, dumpEnd = 0;
unsigned long lastDump = 0;

static uint32_t get32(const uint8_t *p) {
  return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

// State uses the smoothed battery values (1-minute average).
static void buildState(uint8_t s[8]) {
  BatteryInfo b = batteryInfo();
  uint16_t mv = b.known ? b.smoothMv : 0;
  uint32_t secs = currentFace < 0 ? 0 : (uint32_t)((esp_timer_get_time() - faceSinceUs) / 1000000LL);
  s[0] = currentFace < 0 ? 255 : currentFace;
  s[1] = b.known ? b.pct : 255;
  s[2] = mv & 0xFF; s[3] = mv >> 8;
  s[4] = secs; s[5] = secs >> 8; s[6] = secs >> 16; s[7] = secs >> 24;
}

static void printEntry(const LogEntry &e) {
  Serial.printf("  seq %-6lu face %d (%s %-6s) ", (unsigned long)e.seq, e.face, FACE_NAMES[e.face], FACE_ACTIVITIES[e.face]);
  if (e.flags & LOG_UNDATED)
    Serial.printf("undated (boot #%u, uptime %lu s)", e.boot, (unsigned long)(e.start / 1000));
  else if (e.start == 0) Serial.print("start unknown (old firmware)");
  else Serial.printf("start %lu%s", (unsigned long)e.start, (e.flags & LOG_APPROX) ? " (approx)" : "");
  Serial.printf("  dur %lu s\n", (unsigned long)e.duration);
}

static void printLog() {
  Serial.printf("[log] boot #%lu, %d stored session(s) (%d undated), next seq %lu, clock %s",
                (unsigned long)logBootCount(), logCount(), logUndatedCount(), (unsigned long)logNextSeq(),
                logTimeSynced() ? "synced" : "NOT synced");
  if (logTimeSynced()) Serial.printf(" (boot epoch %lu)", (unsigned long)logBootEpoch());
  Serial.println();
  LogEntry e;
  for (uint32_t seq = 0; logFindFrom(seq, e); seq = e.seq + 1) printEntry(e);
  if (currentFace >= 0)
    Serial.printf("  (open session: face %d %s, %lld s so far)\n", currentFace, FACE_ACTIVITIES[currentFace],
                  (long long)((esp_timer_get_time() - faceSinceUs) / 1000000LL));
}

// ---------------- FACE / SESSION ----------------
static void acceptFace(int f, unsigned long now) {
  int64_t nowUs = esp_timer_get_time();
  if (currentFace >= 0) {
    LogEntry e;
    if (logCloseSession(currentFace, faceSinceUs, nowUs, &e)) {
      Serial.printf("[log] session closed:"); printEntry(e);
      if (e.flags & LOG_UNDATED) {
        if (bleConnected()) Serial.println("[ble] live entry held back until the clock is synced");
      } else {
        uint8_t pkt[13]; logEncode(e, pkt);
        if (bleSendLog(pkt)) Serial.println("[ble] live log entry sent");
      }
    }
  }
  // First face after boot: the boot heartbeat covers it. Otherwise (re)start the 30 s debounce.
  if (currentFace >= 0) faceWakeAt = (now + FACE_WAKE_DELAY_MS) | 1;   // |1: never 0
  portENTER_CRITICAL(&faceMux);
  currentFace = f;
  faceSinceUs = nowUs;
  portEXIT_CRITICAL(&faceMux);
  logCheckpoint(f, nowUs);   // replaces the closed session's checkpoint
  Serial.printf("[face] %d (%s) is UP\n", currentFace, FACE_NAMES[currentFace]);
  if (f != 5) buzz(60);   // face 5 (the eyes face) up is the calm one: no buzz
  oledFlip(f);
  showFace(currentFace, true);
  popUntil = now + 250;
  stateDirty = true;
}

// Save the open session now (before a deliberate reboot), not just on the usual schedule.
static void checkpointNow() {
  if (currentFace >= 0) logCheckpoint(currentFace, faceSinceUs);
}

// Put the LEDs back to whatever they should show (after the red warning or the colour preview).
static void restoreLeds() {
  if (currentFace >= 0) showFace(currentFace, popUntil != 0);
  else if (!imuOk()) fillAll(0x400000);   // red = sensor missing
  else { strip.clear(); strip.show(); }
}

// ---------------- GESTURES / SYNC FEEDBACK ----------------
static void openPortalKeepingAll(const char *why) {
  if (netOpenPortal()) {
    Serial.printf("[net] %s: setup portal \"%s\" opening, everything saved is kept (blank fields = keep)\n", why, PORTAL_NAME);
    buzz(150);
  } else {
    Serial.println("[net] setup portal is already open");
  }
}

static void onShake() {
  int64_t upFor = esp_timer_get_time() - faceSinceUs;
  if (currentFace == 5 && upFor >= (int64_t)PORTAL_FACE_MS * 1000) {
    openPortalKeepingAll("shake with the eyes face up");
  } else {
    Serial.println("[gesture] shake: sync now");
    netQueueHeartbeat(true);
  }
}

// Pulse while a sync with feedback is trying (white) or the portal is open (cyan); flash the result.
static void statusTick() {
  switch (netPopSyncResult()) {
    case SYNC_NONE: break;
    case SYNC_OK:           statusFlash(SYNC_OK_RGB, SYNC_FLASH_MS); buzzDouble(); Serial.println("[net] sync OK"); break;
    case SYNC_NO_WIFI:      statusFlash(SYNC_NO_WIFI_RGB, SYNC_FLASH_MS); buzz(500); Serial.println("[net] sync: no known Wi-Fi in range"); break;
    case SYNC_BAD_KEY:      statusFlash(SYNC_BAD_KEY_RGB, SYNC_FLASH_MS); buzzTriple(); Serial.println("[net] sync: bad cube key (401)"); break;
    case SYNC_NO_INTERNET:  statusFlash(SYNC_SERVER_RGB, SYNC_FLASH_MS); Serial.println("[net] sync: Wi-Fi joined but the server can't be reached"); break;
    case SYNC_SERVER_ERROR: statusFlash(SYNC_SERVER_RGB, SYNC_FLASH_MS); Serial.println("[net] sync: server error"); break;
  }
  statusPulse(netSyncBusy() ? SYNC_PULSE_RGB : netPortalOpen() ? PORTAL_PULSE_RGB : 0);
  if (statusUpdate()) restoreLeds();
}

// ---------------- BATTERY ----------------
static void printBattery() {
  float v = batteryVolts();
  if (isnan(v)) { Serial.println("[bat] no divider fitted (HAS_BAT_DIVIDER=0)"); return; }
  Serial.printf("[bat] %.2f V  ~%d%%  (raw reading)\n", v, batteryPercent(v));
  BatteryInfo b = batteryInfo();
  if (!b.known) { Serial.println("[bat] smoothed reading < 2.5 V: battery unknown"); return; }
  Serial.printf("[bat] smoothed %.3f V  ~%d%%  (%d s average%s)\n", b.smoothMv / 1000.0f, b.pct, b.samples,
                b.samples < BAT_SMOOTH_SAMPLES ? ", still filling" : "");
  if (b.chargingValid)
    Serial.printf("[bat] charging (estimated): %s  (3-min change %+d mV, needs >= +%d)\n",
                  b.charging ? "YES" : "no", b.trend3Mv, BAT_CHARGE_RISE_MV);
  else
    Serial.printf("[bat] charging (estimated): unknown for %d more s (needs 3 min of history)\n",
                  BAT_CHARGE_WINDOW_S - b.histSeconds);
  if (b.trend10Valid) Serial.printf("[bat] 10-min trend: %+d mV\n", b.trend10Mv);
  else Serial.printf("[bat] 10-min trend: not ready for %d more s\n", BAT_FULL_WINDOW_S - b.histSeconds);
  Serial.printf("[bat] armed: low20 %s, low15 %s, low10 %s, low5 %s, full %s; charge seen this charge: %s\n",
                b.lowArmed[0] ? "y" : "n", b.lowArmed[1] ? "y" : "n", b.lowArmed[2] ? "y" : "n",
                b.lowArmed[3] ? "y" : "n", b.fullArmed ? "y" : "n", b.chargeSeen ? "yes" : "no");
  netPrintStatus();
}

// Low-battery LED warning: <= 20% and not charging, every 5 min. Charging cancels it.
static void batteryWarningTick(unsigned long now) {
  static bool prevCond = false;
  static unsigned long lastWarn = 0;
  BatteryInfo b = batteryInfo();
  bool cond = b.known && b.chargingValid && b.samples == BAT_SMOOTH_SAMPLES &&
              b.pct <= BAT_WARN_PCT && !b.charging;
  if (cond && (!prevCond || now - lastWarn >= BAT_WARN_PERIOD_MS)) {
    lastWarn = now;
    Serial.printf("[bat] low battery (%d%%): red LED warning\n", b.pct);
    warnStart();
  }
  prevCond = cond;
  if (b.charging && warnActive()) { warnCancel(); restoreLeds(); }
  if (warnUpdate()) restoreLeds();
  if (previewUpdate()) restoreLeds();
}

// ---------------- BLE COMMANDS ----------------
static void handleCommand(const BleCommand &c) {
  if (c.len < 1) return;
  uint8_t op = c.data[0];
  switch (op) {
    case 0x01:   // TIME_SYNC
      if (c.len != 5) break;
      logTimeSync(get32(c.data + 1), "BLE");
      return;
    case 0x02: { // ACK
      if (c.len != 5) break;
      uint32_t seq = get32(c.data + 1);
      uint32_t n = logAck(seq);
      Serial.printf("[cmd] ACK %lu: deleted %lu, %d left\n", (unsigned long)seq, (unsigned long)n, logCount());
      return;
    }
    case 0x03:   // DUMP
      if (c.len != 1) break;
      dumpActive = true;
      dumpNext = 0;
      dumpEnd = logNextSeq();   // entries closed after this are sent live, not again here
      lastDump = 0;
      {
        int undated = logUndatedCount(), dated = logCount() - undated;
        Serial.printf("[cmd] DUMP: %d entr%s", dated, dated == 1 ? "y" : "ies");
        if (undated) Serial.printf(" (%d undated held back: send TIME_SYNC first)", undated);
        Serial.println();
      }
      return;
    case 0x04:   // BUZZ
      if (c.len != 1) break;
      buzz(120);
      Serial.println("[cmd] BUZZ");
      return;
    case 0x05:   // BRIGHTNESS
      if (c.len != 2) break;
      setLedBrightness(c.data[1]);
      if (currentFace >= 0) showFace(currentFace, popUntil != 0); else strip.show();
      Serial.printf("[cmd] BRIGHTNESS %u\n", c.data[1]);
      return;
    case 0x06:   // forget Wi-Fi and key, reboot into the portal
      if (c.len != 1) break;
      Serial.println("[cmd] FORGET WIFI");
      checkpointNow();
      netForgetAndReboot();
      return;
    case 0x07: { // SET_FACE_COLOR: face, r, g, b
      if (c.len != 5 || c.data[1] >= CUSTOM_FACES) break;
      int f = c.data[1];
      uint32_t rgb = (uint32_t)c.data[2] << 16 | (uint32_t)c.data[3] << 8 | c.data[4];
      bool changed = setFaceColor(f, rgb);
      if (f == currentFace) showFace(currentFace, popUntil != 0);
      buzz(40);
      Serial.printf("[cmd] SET_FACE_COLOR face %d -> #%06lX%s\n", f, (unsigned long)rgb, changed ? "" : " (unchanged)");
      return;
    }
  }
  Serial.printf("[cmd] ignored: opcode 0x%02X with %u byte(s)\n", op, c.len);
}

static void dumpTick(unsigned long now) {
  if (!dumpActive) return;
  if (!bleConnected()) { dumpActive = false; return; }
  if (lastDump && now - lastDump < DUMP_PERIOD_MS) return;
  LogEntry e;
  if (!logFindFrom(dumpNext, e, true) || e.seq >= dumpEnd) {   // undated entries are never sent
    dumpActive = false;
    Serial.println("[cmd] DUMP done");
    return;
  }
  uint8_t pkt[13]; logEncode(e, pkt);
  lastDump = now;
  if (bleSendLog(pkt)) dumpNext = e.seq + 1;   // on failure (busy / not subscribed) retry next tick
  else if (!bleLogSubscribed()) { dumpActive = false; Serial.println("[cmd] DUMP aborted: Log not subscribed"); }
}

// ---------------- SERIAL ----------------
static void handleSerial() {
  while (Serial.available()) {
    char c = Serial.read();
    if (c == 'l') { ledChainTest(); showFace(currentFace, false); }
    else if (c == 'v') { buzz(120); Serial.println("[vib] buzz"); }
    else if (c == 'b') { printBattery(); }
    else if (c == 'w') { Serial.printf("[imu] WHO_AM_I=0x%02X\n", imuWhoAmI()); oledPrintStatus(); }
    else if (c == 'o') {
      oledFlip(-1);   // always the happy reaction, whatever face is up
      oledPrintStatus();
      Serial.printf("[imu] longest gap between reads since last 'o': %.1f ms (target %.1f ms)\n",
                    imuGapMaxUs / 1000.0f, IMU_PERIOD_US / 1000.0f);
      imuGapMaxUs = 0;
    }
    else if (c == 's') { streamAccel = !streamAccel; Serial.printf("[imu] stream %s\n", streamAccel ? "on" : "off"); }
    else if (c == 'i') {
      intTest = !intTest;
      if (intTest) {
        mpuWrite(0x1F, 20);    // motion threshold (~40 mg per LSB on most parts)
        mpuWrite(0x20, 1);     // motion duration
        mpuWrite(0x37, 0x30);  // INT active high, latched, cleared on any read
        mpuWrite(0x38, 0x40);  // enable motion interrupt
        Serial.println("[int] motion interrupt ON: tap/move the cube, watch for [int] lines");
      } else {
        mpuWrite(0x38, 0x00);
        Serial.println("[int] motion interrupt OFF");
      }
    }
    else if (c == 'q') { printQuat = !printQuat; Serial.printf("[imu] quaternion print %s\n", printQuat ? "on" : "off"); }
    else if (c == 'g') { printLog(); }
    else if (c == 'F') {
      static const char *FAKE[] = {"low20", "low15", "low10", "low5", "full"};
      static int fakeIdx = 0;
      const char *ev = FAKE[fakeIdx];
      fakeIdx = (fakeIdx + 1) % 5;
      BatteryInfo b = batteryInfo();
      Serial.printf("[bat] test alert %s queued with \"test\": true (next F sends %s)\n", ev, FAKE[fakeIdx]);
      netQueueAlert(ev, b.known ? b.pct : -1, b.known ? b.smoothMv : 0, b.charging, true);
    }
    else if (c == 'U') { Serial.println("[net] sync now: session upload + heartbeat, with feedback"); netQueueHeartbeat(true); }
    else if (c == 'E') { openPortalKeepingAll("serial E"); }
    else if (c == 'c') { printFaceColors(); }
    else if (c == 'P') { Serial.println("[led] colour preview: each face for 1.5 s"); previewStart(); }
    else if (c == 'R') { Serial.println("[bat] red warning test"); warnStart(); }
    else if (c == 'W') { checkpointNow(); netForgetAndReboot(); }
  }
}

// ---------------- SETUP / LOOP ----------------
void setup() {
  Serial.begin(115200);
  delay(800);
  Serial.println("\n=== CUBIE firmware " FW_VERSION " ===");

  faceColorsBegin();
  hwBegin();

  if (imuBegin()) {
    Serial.printf("[imu] found at 0x%02X, WHO_AM_I=0x%02X (0x68 = MPU-6050; 0x70/0x71/0x98 = clone, still fine)\n",
                  imuAddress(), imuWhoAmI());
    Serial.println("[imu] calibrating gyro: keep the cube still for a second");
  } else {
    Serial.printf("[imu] NOT FOUND: check SDA=GPIO%d, SCL=GPIO%d, VCC=3V3, GND\n", PIN_SDA, PIN_SCL);
    fillAll(0x400000);   // red = sensor missing
  }
  oledBegin();           // same I2C bus as the MPU-6050

  logBegin();
  batteryBegin();
  bleBegin();
  netBegin();            // opens the setup portal in its own task if no Wi-Fi is saved
  netQueueHeartbeat();   // boot heartbeat: sent once Wi-Fi connects

  buzz(80);
  Serial.println("Commands: l=LED test  v=buzz  b=battery  w=sensor ID  s=stream accel  i=motion interrupt test"
                 "  q=quaternion  g=session log  F=test alert  U=sync now  E=setup portal (keep all)  R=red warning  W=forget Wi-Fi"
                 "  c=face colours  P=colour preview  o=OLED");
}

void loop() {
  unsigned long now = millis();
  vibUpdate();
  handleSerial();

  // ---- BLE events and commands (queued from the BLE task) ----
  if (blePopConnected()) {
    Serial.println("[ble] connected");
    buzzDouble();
    stateDirty = true;
  }
  if (blePopDisconnected()) { Serial.println("[ble] disconnected, advertising again"); dumpActive = false; }
  static bool prevOrientSub = false, prevLogSub = false;
  if (bleOrientSubscribed() != prevOrientSub) {
    prevOrientSub = !prevOrientSub;
    Serial.printf("[ble] orientation notify %s\n", prevOrientSub ? "ON" : "off");
  }
  if (bleLogSubscribed() != prevLogSub) {
    prevLogSub = !prevLogSub;
    Serial.printf("[ble] log notify %s\n", prevLogSub ? "ON" : "off");
  }
  BleCommand cmd;
  while (blePopCommand(cmd)) handleCommand(cmd);
  dumpTick(now);

  // ---- IMU at 200 Hz ----
  if (imuOk()) {
    // motion interrupt test
    if (intTest && digitalRead(PIN_INT) == HIGH) {
      uint8_t st = 0; mpuRead(0x3A, &st, 1);   // reading clears the latch
      Serial.printf("[int] MOTION (status 0x%02X): INT pin works, deep-sleep wake will work\n", st);
    }

    static unsigned long lastFailMsg = 0;
    uint32_t us = micros();
    if (us - lastSampleUs >= IMU_PERIOD_US) {
      if (lastSampleUs && us - lastSampleUs > imuGapMaxUs) imuGapMaxUs = us - lastSampleUs;
      lastSampleUs = us;
      ImuSample s;
      if (!imuRead(s)) {
        if (now - lastFailMsg >= 1000) { lastFailMsg = now; Serial.println("[imu] read failed"); }
      } else {
        imuUpdate(s, us);
        float gb[3]; imuGyroBias(gb);
        float gx = s.gx - gb[0], gy = s.gy - gb[1], gz = s.gz - gb[2];
        cubeMoving = sqrtf(gx * gx + gy * gy + gz * gz) > OLED_MOTION_DPS || candidate != currentFace;
        if (shakeUpdate(s.ax, s.ay, s.az, now)) onShake();

        if (streamAccel && now - lastPrint >= 200) {
          lastPrint = now;
          Serial.printf("ax=%+.2f ay=%+.2f az=%+.2f  |g|=%.2f\n", s.ax, s.ay, s.az,
                        sqrtf(s.ax * s.ax + s.ay * s.ay + s.az * s.az));
        }

        int f = faceUp(s.ax, s.ay, s.az);
        if (f != candidate) { candidate = f; candidateSince = now; }
        // only accept a new face once it's been stable for 400 ms (no flicker mid-flip)
        if (candidate >= 0 && candidate != currentFace && now - candidateSince > FACE_STABLE_MS)
          acceptFace(candidate, now);
      }
    }

    // face byte: settled face, or 255 while moving / not yet accepted
    uint8_t faceByte = (candidate >= 0 && candidate == currentFace) ? currentFace : 255;

    static unsigned long lastOrient = 0;
    if (bleOrientSubscribed() && now - lastOrient >= ORIENT_PERIOD_MS) {
      lastOrient = now;
      float q[4]; imuQuat(q);
      bleSendOrientation(q, faceByte);
    }

    static unsigned long lastQuatPrint = 0;
    if (printQuat && now - lastQuatPrint >= 100) {
      lastQuatPrint = now;
      float q[4]; imuQuat(q);
      Serial.printf("q w=%+.3f x=%+.3f y=%+.3f z=%+.3f  face=%d%s\n", q[0], q[1], q[2], q[3],
                    faceByte == 255 ? -1 : faceByte, imuCalibrated() ? "" : "  (gyro not calibrated yet: tilt only)");
    }
  }

  // ---- OLED: same task as the IMU (Wire isn't thread-safe), only between IMU reads ----
  int32_t oledBudget = imuOk() ? (int32_t)IMU_PERIOD_US - (int32_t)(micros() - lastSampleUs) - 500 : 3000;
  oledTick(now, currentFace, cubeMoving, oledBudget);

  // ---- Battery: smoothing, alert events, heartbeat, LED warning ----
  const char *events[4];
  int nev = batteryUpdate(events, 4);
  if (nev) {
    BatteryInfo b = batteryInfo();
    for (int i = 0; i < nev; i++) {
      Serial.printf("[bat] ALERT %s (%d%%, %d mV)\n", events[i], b.pct, b.smoothMv);
      netQueueAlert(events[i], b.pct, b.smoothMv, b.charging);
    }
  }
  static unsigned long lastHeartbeat = now;   // the boot heartbeat is queued in setup()
  if (now - lastHeartbeat >= HEARTBEAT_PERIOD_MS) {
    lastHeartbeat = now;
    netQueueHeartbeat();
  }
  if (faceWakeAt && (long)(now - faceWakeAt) >= 0) {
    faceWakeAt = 0;
    Serial.println("[net] face changed 30 s ago: Wi-Fi wake (heartbeat + session upload)");
    netQueueHeartbeat();
  }
  batteryWarningTick(now);
  statusTick();

  // ---- Open-session checkpoint (10/30/60 s into a session, then every 2 min) ----
  static unsigned long lastCkTick = 0;
  if (currentFace >= 0 && now - lastCkTick >= 250) { lastCkTick = now; logCheckpointTick(currentFace, faceSinceUs); }

  // ---- State characteristic ----
  static unsigned long lastStateRefresh = 0, lastStateNotify = 0;
  if (stateDirty || now - lastStateRefresh >= STATE_REFRESH_MS) {
    lastStateRefresh = now;
    bool notify = stateDirty || now - lastStateNotify >= STATE_NOTIFY_MS;
    if (notify) lastStateNotify = now;
    stateDirty = false;
    uint8_t st[8]; buildState(st);
    bleSetState(st, notify);
  }

  // Colours from the web app (via /cube-battery), handed over by the Wi-Fi task
  if (uint8_t changed = faceColorsPoll()) {
    Serial.printf("[faces] colours updated from the web app (faces mask 0x%02X)\n", changed);
    if (currentFace >= 0 && currentFace < CUSTOM_FACES && (changed & (1 << currentFace)))
      showFace(currentFace, popUntil != 0);
  }

  if (popUntil && now > popUntil) { popUntil = 0; showFace(currentFace, false); }
}
