#include "hw.h"
#include "config.h"

Adafruit_NeoPixel strip(NUM_LEDS, PIN_LED, NEO_GRB + NEO_KHZ800);

void hwBegin() {
  pinMode(PIN_VIB, OUTPUT); digitalWrite(PIN_VIB, LOW);
  pinMode(PIN_INT, INPUT);
  strip.begin();
  strip.setBrightness(BRIGHTNESS);
  fillAll(0x202020); delay(150); strip.clear(); strip.show();
}

// ---------------- LEDS ----------------
void fillAll(uint32_t c) {
  for (int i = 0; i < NUM_LEDS; i++) strip.setPixelColor(i, c);
  strip.show();
}

uint32_t scale(uint32_t c, float k) {
  uint8_t r = ((c >> 16) & 0xFF) * k, g = ((c >> 8) & 0xFF) * k, b = (c & 0xFF) * k;
  return strip.Color(r, g, b);
}

uint32_t ledColor(uint32_t rgb) {
  uint8_t r = rgb >> 16, g = rgb >> 8, b = rgb;
  uint8_t mx = max(r, max(g, b)), mn = min(r, min(g, b));
  if (mx == 0) return 0;
  if ((mx - mn) * 4 < mx) {   // saturation < 25%: a white, keep it white at full value
    return strip.gamma32(strip.Color(r * 255 / mx, g * 255 / mx, b * 255 / mx));
  }
  // hue in 0..65535 for ColorHSV (0 = red, 21845 = green, 43690 = blue)
  float d = mx - mn, h;
  if (mx == r)      h = fmodf((g - b) / d, 6.0f);
  else if (mx == g) h = (b - r) / d + 2.0f;
  else              h = (r - g) / d + 4.0f;
  if (h < 0) h += 6.0f;
  uint16_t hue = (uint16_t)(h / 6.0f * 65536.0f);
  return strip.gamma32(strip.ColorHSV(hue, 255, 255));
}

static int8_t previewFace = -1;
static uint32_t previewNext = 0;

// What the LEDs show for face f. Face 5 (the eyes face) is a steady, low warm white.
static uint32_t faceLeds(int f, bool pop) {
  uint32_t c = ledColor(FACE_COLORS[f]);
  if (f == 5) return scale(c, FACE5_LED_LEVEL);
  return pop ? c : scale(c, 0.6f);
}

void showFace(int f, bool pop) {
  if (f < 0 || warnActive() || previewActive() || statusActive()) return;
  fillAll(faceLeds(f, pop));
}

void setLedBrightness(uint8_t b) { strip.setBrightness(b); }

// ---------------- LOW-BATTERY WARNING (pure red) ----------------
static int8_t warnStep = -1;          // 0,2,4 = on; 1,3,5 = off; -1 = idle
static uint32_t warnStepEnd = 0;

static uint32_t warnColor() { return strip.gamma32(strip.Color(255, 0, 0)); }   // pure red

void warnStart() {
  warnStep = 0;
  fillAll(warnColor());
  warnStepEnd = millis() + 250;
}

void warnCancel() { warnStep = -1; }
bool warnActive() { return warnStep >= 0; }

bool warnUpdate() {
  if (warnStep < 0) return false;
  uint32_t now = millis();
  if ((int32_t)(now - warnStepEnd) < 0) return false;
  if (++warnStep >= 6) { warnStep = -1; return true; }
  fillAll(warnStep % 2 == 0 ? warnColor() : 0);
  warnStepEnd = now + 250;
  return false;
}

void ledChainTest() {
  Serial.println("[led] chain test: each LED in order (watch for gaps = bad joint)");
  for (int i = 0; i < NUM_LEDS; i++) {
    strip.clear(); strip.setPixelColor(i, 0xFFFFFF); strip.show();
    Serial.printf("  LED %d (face %d)\n", i, i / LEDS_PER_FACE);
    delay(120);
  }
  Serial.println("[led] each face's LEDs in that face's colour");
  for (int f = 0; f < FACES; f++) {
    int seg = FACE_TO_SEG[f];
    if (seg < 0) { Serial.printf("  face %d (%s): no LEDs\n", f, FACE_NAMES[f]); continue; }
    strip.clear();
    for (int k = 0; k < LEDS_PER_FACE; k++) strip.setPixelColor(seg * LEDS_PER_FACE + k, ledColor(FACE_COLORS[f]));
    strip.show();
    Serial.printf("  face %d (%s) -> LED piece %d\n", f, FACE_NAMES[f], seg);
    delay(600);
  }
  strip.clear(); strip.show();
}

// ---------------- COLOUR PREVIEW (serial P) ----------------
static void previewShow() {
  uint32_t c = faceLeds(previewFace, false);   // the settled look you see on the desk
  fillAll(c);
  Serial.printf("[led] face %d (%s): #%06lX -> LED %3lu,%3lu,%3lu (settled level, brightness %d)\n", previewFace,
                FACE_NAMES[previewFace], (unsigned long)FACE_COLORS[previewFace],
                (unsigned long)(c >> 16 & 0xFF), (unsigned long)(c >> 8 & 0xFF), (unsigned long)(c & 0xFF),
                strip.getBrightness());
  previewNext = millis() + 1500;
}

void previewStart() { previewFace = 0; previewShow(); }
bool previewActive() { return previewFace >= 0; }

bool previewUpdate() {
  if (previewFace < 0 || (int32_t)(millis() - previewNext) < 0) return false;
  if (++previewFace >= FACES) { previewFace = -1; return true; }
  previewShow();
  return false;
}

// ---------------- SYNC / PORTAL STATUS ----------------
static uint32_t pulseRgb = 0, flashRgb = 0, flashEnd = 0, lastStatusDraw = 0;
static bool statusWasActive = false;

void statusPulse(uint32_t rgb) { pulseRgb = rgb; }
void statusFlash(uint32_t rgb, uint16_t ms) { flashRgb = rgb; flashEnd = millis() + ms; lastStatusDraw = 0; }
static bool flashing() { return flashRgb && (int32_t)(millis() - flashEnd) < 0; }
bool statusActive() { return pulseRgb || flashing(); }

bool statusUpdate() {
  if (flashRgb && !flashing()) { flashRgb = 0; lastStatusDraw = 0; }
  if (!statusActive()) {
    bool ended = statusWasActive;
    statusWasActive = false;
    return ended;
  }
  statusWasActive = true;
  uint32_t now = millis();
  if (warnActive() || previewActive() || (lastStatusDraw && now - lastStatusDraw < 30)) return false;
  lastStatusDraw = now;
  if (flashRgb) { fillAll(ledColor(flashRgb)); return false; }
  float k = 0.05f + 0.55f * (0.5f - 0.5f * cosf(2.0f * PI * (now % 2000) / 2000.0f));   // 2 s breath
  fillAll(scale(ledColor(pulseRgb), k));
  return false;
}

// ---------------- VIBRATION ----------------
// A pattern is a list of durations: on, off, on, off, ...
static uint16_t vibSteps[8];
static uint8_t vibCount = 0, vibIdx = 0;
static uint32_t vibStepEnd = 0;

static void vibStart(const uint16_t *steps, uint8_t n) {
  for (uint8_t i = 0; i < n; i++) vibSteps[i] = steps[i];
  vibCount = n; vibIdx = 0;
  digitalWrite(PIN_VIB, HIGH);
  vibStepEnd = millis() + vibSteps[0];
}

void buzz(int ms) { uint16_t s[1] = {(uint16_t)ms}; vibStart(s, 1); }
void buzzDouble() { const uint16_t s[3] = {60, 90, 60}; vibStart(s, 3); }
void buzzTriple() { const uint16_t s[5] = {60, 90, 60, 90, 60}; vibStart(s, 5); }

void vibUpdate() {
  if (!vibCount) return;
  uint32_t now = millis();
  if ((int32_t)(now - vibStepEnd) < 0) return;
  vibIdx++;
  if (vibIdx >= vibCount) { digitalWrite(PIN_VIB, LOW); vibCount = 0; return; }
  digitalWrite(PIN_VIB, (vibIdx % 2 == 0) ? HIGH : LOW);
  vibStepEnd = now + vibSteps[vibIdx];
}

// ---------------- BATTERY ----------------
float batteryVolts() {
#if HAS_BAT_DIVIDER
  uint32_t mv = 0;
  for (int i = 0; i < 8; i++) mv += analogReadMilliVolts(PIN_BAT);
  return (mv / 8.0f) * 2.0f / 1000.0f;            // 2x100k divider halves it
#else
  return NAN;
#endif
}

// Rough LiPo charge % from resting voltage (read on battery, not while charging)
int batteryPercent(float v) {
  const float V[] = {3.30f, 3.60f, 3.70f, 3.75f, 3.80f, 3.87f, 3.95f, 4.05f, 4.15f};
  const int   P[] = {   0,    10,    25,    40,    50,    60,    75,    90,   100};
  if (isnan(v)) return -1;
  if (v <= V[0]) return 0;
  for (int i = 1; i < 9; i++)
    if (v <= V[i]) return P[i-1] + (int)((v - V[i-1]) / (V[i] - V[i-1]) * (P[i] - P[i-1]));
  return 100;
}
