#include "oled.h"
#include "config.h"
#include "battery.h"
#include <Wire.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>

// clkAfter = 400 kHz: the library would otherwise drop the shared bus to 100 kHz
// after begin(), slowing every MPU-6050 read.
static Adafruit_SSD1306 gfx(OLED_W, OLED_H, &Wire, -1, 400000UL, 400000UL);

static bool ok = false;
static uint8_t *buf = nullptr;              // library framebuffer, SSD1306 page layout
static uint8_t shown[OLED_W * OLED_H / 8];  // what the panel shows now
static const int CHUNK = 32;                // bytes per I2C data write (Wire buffer is 128)
static const int CHUNKS = sizeof(shown) / CHUNK;
static int nextChunk = CHUNKS;              // CHUNKS = frame fully sent
static int failCount = 0;
static float chunkCost = OLED_CHUNK_US;    // measured worst-ish time per chunk (decays slowly)

static bool screenOff = false, dimmed = false;
static int rotation = -1;
static uint32_t lastMotionMs = 0, lastRenderMs = 0;
static uint32_t happyUntil = 0, batteryUntil = 0;

// googly pupils: spring towards a glance target, bounce off the eye rim
static float px = 0, py = 0, vx = 0, vy = 0, tx = 0, ty = 0;
static uint32_t nextGlance = 0, nextBlink = 0, blinkStart = 0;
static bool doubleBlink = false;
static int curFace = -1;                    // accepted face, from oledTick
static uint32_t nextPeek = 0, peekUntil = 0;   // face 5 up: lazy half-open peeks

// fps measurement for 'o'
static uint32_t fpsFrames = 0, fpsSince = 0;
static float fps = 0;

// ---------------- I2C (loop task only) ----------------
static bool sendCmds(const uint8_t *c, uint8_t n) {
  Wire.beginTransmission(OLED_ADDR);
  Wire.write((uint8_t)0x00);   // control byte: commands follow
  Wire.write(c, n);
  return Wire.endTransmission() == 0;
}

static bool sendChunk(int i) {
  uint8_t page = i / (OLED_W / CHUNK), col = (i % (OLED_W / CHUNK)) * CHUNK;
  const uint8_t addr[] = {0x21, col, (uint8_t)(col + CHUNK - 1), 0x22, page, page};
  if (!sendCmds(addr, sizeof(addr))) return false;
  Wire.beginTransmission(OLED_ADDR);
  Wire.write((uint8_t)0x40);   // control byte: display data follows
  Wire.write(buf + i * CHUNK, CHUNK);
  if (Wire.endTransmission() != 0) return false;
  memcpy(shown + i * CHUNK, buf + i * CHUNK, CHUNK);
  return true;
}

static void noteResult(bool good) {
  if (good) { failCount = 0; return; }
  if (++failCount >= 20) {
    ok = false;
    Serial.println("[oled] 20 I2C errors in a row: display disabled (check SDA/SCL, then reboot)");
  }
}

static void setContrast(uint8_t c) { const uint8_t cmd[] = {0x81, c}; noteResult(sendCmds(cmd, 2)); }
static void setPower(bool on) { const uint8_t cmd[] = {(uint8_t)(on ? 0xAF : 0xAE)}; noteResult(sendCmds(cmd, 1)); }

bool oledBegin() {
  Wire.beginTransmission(OLED_ADDR);
  if (Wire.endTransmission() != 0) {
    Serial.printf("[oled] NOT FOUND at 0x%02X: check it shares SDA=GPIO%d, SCL=GPIO%d, VCC=3V3, GND\n",
                  OLED_ADDR, PIN_SDA, PIN_SCL);
    return false;
  }
  // periphBegin = false: Wire is already running at 400 kHz for the MPU-6050.
  if (!gfx.begin(SSD1306_SWITCHCAPVCC, OLED_ADDR, false, false)) {
    Serial.println("[oled] init failed (out of memory?)");
    return false;
  }
  buf = gfx.getBuffer();
  ok = true;
  setContrast(OLED_CONTRAST);
  // Clear the panel now (blocking is fine in setup: the IMU loop isn't running yet).
  gfx.clearDisplay();
  for (int i = 0; i < CHUNKS && ok; i++) noteResult(sendChunk(i));
  lastMotionMs = millis();
  Serial.printf("[oled] SSD1306 %dx%d at 0x%02X ready\n", OLED_W, OLED_H, OLED_ADDR);
  return ok;
}

bool oledOk() { return ok; }

void oledFlip(int face) {
  uint32_t now = millis();
  if (face == 5) {   // screen up: relaxed, not excited
    happyUntil = now;
    batteryUntil = now + OLED_BATTERY_MS;
    lastMotionMs = now;
    nextPeek = now + random(6000, 10000);
    return;
  }
  happyUntil = now + OLED_HAPPY_MS;
  batteryUntil = now + OLED_BATTERY_MS;
  lastMotionMs = now;
  // googly wobble
  vx += random(-60, 61);
  vy += random(-40, 41);
  nextGlance = now + OLED_HAPPY_MS + 300;
}

// ---------------- drawing ----------------
struct Layout { int cxL, cxR, cy, r, pr; };

static Layout layout(uint32_t now) {
  int W = gfx.width(), H = gfx.height();
  Layout L;
  if (W >= H) { L.r = 21; L.pr = 9; L.cxL = W / 2 - 26; L.cxR = W / 2 + 26; L.cy = H / 2 + 2; }
  else        { L.r = 13; L.pr = 6; L.cxL = W / 2 - 15; L.cxR = W / 2 + 15; L.cy = H / 2; }   // 64 wide: +-2 px drift still fits
  // slow pixel drift against burn-in: the whole face wanders +-2 px
  int dx = (int)lroundf(2.0f * sinf(now / 7300.0f));
  int dy = (int)lroundf(2.0f * sinf(now / 11100.0f + 1.0f));
  L.cxL += dx; L.cxR += dx; L.cy += dy;
  return L;
}

static void stepPupils(float dt, float maxOff) {
  const float k = 60.0f, c = 7.0f;   // a little under-damped: googly
  vx += (k * (tx - px) - c * vx) * dt;
  vy += (k * (ty - py) - c * vy) * dt;
  px += vx * dt; py += vy * dt;
  float d = sqrtf(px * px + py * py);
  if (d > maxOff) {                  // hit the rim: clamp and bounce
    float nx = px / d, ny = py / d;
    px = nx * maxOff; py = ny * maxOff;
    float vn = vx * nx + vy * ny;
    if (vn > 0) { vx -= 1.6f * vn * nx; vy -= 1.6f * vn * ny; }
  }
}

// 0 = open, 1 = closed
static float blinkAmount(uint32_t now, bool sleepy) {
  if (!blinkStart || (int32_t)(now - blinkStart) < 0) return 0;   // none, or 2nd of a double not yet due
  float s = sleepy ? 2.0f : 1.0f;
  uint32_t t = now - blinkStart;
  float close = 90 * s, hold = close + 60 * s, open = hold + 110 * s;
  if (t < close) return t / close;
  if (t < hold) return 1;
  if (t < open) return 1 - (t - hold) / (open - hold);
  blinkStart = doubleBlink ? now + 80 : 0;   // second blink right after
  doubleBlink = false;
  return 0;
}

static void drawEye(int cx, int cy, const Layout &L, float lid) {
  int r = L.r;
  gfx.fillCircle(cx, cy, r, SSD1306_WHITE);
  int ppx = cx + (int)lroundf(px), ppy = cy + (int)lroundf(py);
  gfx.fillCircle(ppx, ppy, L.pr, SSD1306_BLACK);
  gfx.fillCircle(ppx - L.pr / 3, ppy - L.pr / 3, max(1, L.pr / 4), SSD1306_WHITE);   // glint
  if (lid >= 0.95f) {   // closed: just a line
    gfx.fillRect(cx - r - 1, cy - r - 1, 2 * r + 3, 2 * r + 3, SSD1306_BLACK);
    gfx.fillRoundRect(cx - r, cy - 1, 2 * r + 1, 3, 1, SSD1306_WHITE);
  } else if (lid > 0) { // top lid comes down
    int h = (int)(lid * (2 * r + 2));
    gfx.fillRect(cx - r - 1, cy - r - 1, 2 * r + 3, h, SSD1306_BLACK);
  }
}

static void drawHappyEye(int cx, int cy, const Layout &L, uint32_t now) {
  // "^" arch: a disc with a lower disc carved out, bottom cut flat; bobs a little
  int r = L.r - 2;
  int bob = (int)lroundf(1.5f * sinf(now / 90.0f));
  int base = cy + r / 3 + bob;
  gfx.fillCircle(cx, base, r, SSD1306_WHITE);
  gfx.fillCircle(cx, base + r * 2 / 5, r - 2, SSD1306_BLACK);
  gfx.fillRect(cx - r - 1, base + 1, 2 * r + 3, r + 2, SSD1306_BLACK);
}

static void drawRelaxedEye(int cx, int cy, const Layout &L, uint32_t now) {
  // closed, contented "u" arc that breathes slowly (+-1 px over ~4 s)
  int r = L.r - 2;
  int breathe = (int)lroundf(1.0f * sinf(now / 640.0f));
  int base = cy - r / 3 + breathe;
  gfx.fillCircle(cx, base, r, SSD1306_WHITE);
  gfx.fillCircle(cx, base - r * 2 / 5, r - 2, SSD1306_BLACK);
  gfx.fillRect(cx - r - 1, base - r - 2, 2 * r + 3, r + 2, SSD1306_BLACK);
}

static void drawZ(const Layout &L, uint32_t now, uint32_t period) {   // a little "z" drifting up
  float ph = (now % period) / (float)period;
  gfx.setTextSize(1);
  gfx.setTextColor(SSD1306_WHITE);
  gfx.setCursor(2 + (int)(ph * 6), (int)(L.cy - L.r - 2 - ph * 10));
  gfx.print('z');
}

static void drawBattery(const BatteryInfo &b) {
  char txt[6];
  if (b.known) snprintf(txt, sizeof(txt), "%d%%", b.pct); else strcpy(txt, "--%");
  int tw = strlen(txt) * 6;
  int x = gfx.width() - tw;
  gfx.setTextSize(1);
  gfx.setTextColor(SSD1306_WHITE);
  gfx.setCursor(x, 0);
  gfx.print(txt);
  int bx = x - 15;   // tiny battery icon
  gfx.drawRect(bx, 1, 11, 6, SSD1306_WHITE);
  gfx.fillRect(bx + 11, 3, 1, 2, SSD1306_WHITE);
  if (b.known) gfx.fillRect(bx + 1, 2, (9 * constrain(b.pct, 0, 100) + 50) / 100, 4, SSD1306_WHITE);
}

static void render(uint32_t now) {
  BatteryInfo b = batteryInfo();
  bool sleepy = b.known && b.pct < OLED_SLEEPY_PCT;
  bool happy = (int32_t)(happyUntil - now) > 0;
  Layout L = layout(now);
  float maxOff = L.r - L.pr - 2;

  // glances: every 1.5-4.5 s look somewhere new (sleepy: mostly down, slower)
  if ((int32_t)(now - nextGlance) >= 0) {
    if (random(100) < 30) { tx = 0; ty = 0; }
    else {
      float a = random(0, 628) / 100.0f, m = maxOff * random(50, 95) / 100.0f;
      tx = m * cosf(a); ty = m * sinf(a);
    }
    if (sleepy) ty = maxOff * 0.6f;
    nextGlance = now + random(1500, 4500) * (sleepy ? 2 : 1);
  }
  // blinks: every 2-6 s, sometimes double (sleepy: more often, slower)
  if (!blinkStart && (int32_t)(now - nextBlink) >= 0) {
    blinkStart = now;
    doubleBlink = !sleepy && random(100) < 12;
    nextBlink = now + (sleepy ? random(1500, 3500) : random(2000, 6000));
  }
  float dt = lastRenderMs ? min(0.1f, (now - lastRenderMs) / 1000.0f) : 0.06f;
  stepPupils(dt, maxOff);

  gfx.clearDisplay();
  if (curFace == 5 && !happy) {
    // Screen facing up: relaxed. Eyes closed, breathing, with a lazy peek every 8-14 s.
    if ((int32_t)(now - nextPeek) >= 0) {
      peekUntil = now + 1500;
      nextPeek = now + random(8000, 14000);
      tx = random(-3, 4); ty = maxOff * 0.75f;  // drowsy look, low under the lids
    }
    if ((int32_t)(peekUntil - now) > 0) {
      drawEye(L.cxL, L.cy, L, OLED_PEEK_LID);
      drawEye(L.cxR, L.cy, L, OLED_PEEK_LID);
    } else {
      drawRelaxedEye(L.cxL, L.cy, L, now);
      drawRelaxedEye(L.cxR, L.cy, L, now);
    }
    drawZ(L, now, 3200);
  } else if (happy) {
    drawHappyEye(L.cxL, L.cy, L, now);
    drawHappyEye(L.cxR, L.cy, L, now);
  } else {
    float lid = max(blinkAmount(now, sleepy), sleepy ? OLED_SLEEPY_LID : 0.0f);
    drawEye(L.cxL, L.cy, L, lid);
    drawEye(L.cxR, L.cy, L, lid);
    if (sleepy) drawZ(L, now, 2400);
  }
  if ((int32_t)(batteryUntil - now) > 0) drawBattery(b);

  // queue the chunks that changed
  nextChunk = 0;
  lastRenderMs = now;
  fpsFrames++;
  if (now - fpsSince >= 2000) { fps = fpsFrames * 1000.0f / (now - fpsSince); fpsFrames = 0; fpsSince = now; }
}

static bool chunkDirty(int i) { return memcmp(buf + i * CHUNK, shown + i * CHUNK, CHUNK) != 0; }

void oledTick(uint32_t now, int face, bool moving, int32_t budgetUs) {
  if (!ok) return;
  curFace = face;

  // Face 5 (the screen) points down when +Z (face 4) is up: switch it off.
  bool down = (face == 4);
  if (down != screenOff) {
    screenOff = down;
    setPower(!down);
    if (!down) { lastMotionMs = now; nextChunk = CHUNKS; }
    return;
  }
  if (screenOff) return;

  // Upright for the face the cube is resting on (face 5 up: keep the last rotation).
  if (face >= 0 && face < 4 && OLED_ROT_FOR_FACE[face] != rotation && nextChunk >= CHUNKS) {
    rotation = OLED_ROT_FOR_FACE[face];
    gfx.setRotation(rotation);
  }

  // Dim after 2 min without motion; any motion or flip brings it back.
  if (moving) lastMotionMs = now;
  bool wantDim = now - lastMotionMs >= OLED_DIM_AFTER_MS;
  if (wantDim != dimmed) {
    dimmed = wantDim;
    setContrast(dimmed ? OLED_CONTRAST_DIM : OLED_CONTRAST);
    return;
  }

  // Send changed chunks while there's time before the next IMU read (~0.9 ms each).
  uint32_t t0 = micros();
  while (nextChunk < CHUNKS && ok) {
    if (!chunkDirty(nextChunk)) { nextChunk++; continue; }
    if ((int32_t)(budgetUs - (int32_t)(micros() - t0)) < (int32_t)chunkCost) return;
    uint32_t c0 = micros();
    noteResult(sendChunk(nextChunk));
    chunkCost = max(chunkCost * 0.995f, (float)(micros() - c0));
    nextChunk++;
  }

  // Frame fully sent: render the next one at ~16 fps (rendering takes ~1 ms of CPU).
  if (nextChunk >= CHUNKS && now - lastRenderMs >= OLED_FRAME_MS && budgetUs >= 2 * (int32_t)chunkCost)
    render(now);
}

void oledPrintStatus() {
  if (!ok) { Serial.printf("[oled] not running (nothing found at 0x%02X, or disabled after I2C errors)\n", OLED_ADDR); return; }
  Serial.printf("[oled] 0x%02X  %s%s  rotation %d  %.1f fps  %.0f us/chunk\n", OLED_ADDR,
                screenOff ? "OFF (face 5 points down)" : "on", dimmed ? ", dimmed (2 min still)" : "",
                rotation < 0 ? 0 : rotation, fps, chunkCost);
}
