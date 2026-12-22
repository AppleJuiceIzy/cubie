#include "battery.h"
#include "config.h"
#include "hw.h"

static const int   LOW_PCT[4]   = {20, 15, 10, 5};
static const char *LOW_NAME[4]  = {"low20", "low15", "low10", "low5"};
static const int   HIST_LEN     = BAT_FULL_WINDOW_S / BAT_HIST_PERIOD_S + 1;   // 61 points = 10 min
static const int   CHARGE_STEPS = BAT_CHARGE_WINDOW_S / BAT_HIST_PERIOD_S;    // 18
static const int   FULL_STEPS   = BAT_FULL_WINDOW_S / BAT_HIST_PERIOD_S;      // 60

static uint16_t raw[BAT_SMOOTH_SAMPLES];   // mV, ring
static int rawCount = 0, rawHead = 0;
static uint32_t rawSum = 0;
static int16_t hist[HIST_LEN];             // smoothed mV every 10 s, ring
static int histCount = 0, histHead = 0;
static int sinceHist = 0;
static uint32_t lastSample = 0;
static bool started = false;

static BatteryInfo info;
static portMUX_TYPE mux = portMUX_INITIALIZER_UNLOCKED;

void batteryBegin() {
  memset(&info, 0, sizeof(info));
  info.pct = -1;
  for (int i = 0; i < 4; i++) info.lowArmed[i] = true;
  info.fullArmed = true;
}

BatteryInfo batteryInfo() {
  portENTER_CRITICAL(&mux);
  BatteryInfo c = info;
  portEXIT_CRITICAL(&mux);
  return c;
}

// smoothed mV `steps` history points ago (steps * 10 s)
static int histAgo(int steps) {
  int idx = (histHead - 1 - steps + HIST_LEN * 2) % HIST_LEN;
  return hist[idx];
}

int batteryUpdate(const char *events[], int maxEvents) {
  uint32_t now = millis();
  if (started && now - lastSample < BAT_SAMPLE_MS) return 0;
  started = true;
  lastSample = now;

  BatteryInfo b = batteryInfo();
  int n = 0;

  float v = batteryVolts();
  if (isnan(v)) {
    b.known = false; b.pct = -1; b.rawMv = 0;
  } else {
    int mv = (int)lroundf(v * 1000.0f);
    b.rawMv = mv;
    if (rawCount == BAT_SMOOTH_SAMPLES) rawSum -= raw[rawHead]; else rawCount++;
    raw[rawHead] = mv; rawSum += mv;
    rawHead = (rawHead + 1) % BAT_SMOOTH_SAMPLES;
    b.smoothMv = rawSum / rawCount;
    b.samples = rawCount;
    b.known = b.smoothMv >= 2500;
    b.pct = b.known ? batteryPercent(b.smoothMv / 1000.0f) : -1;

    // trend history: one smoothed point every 10 s
    if (++sinceHist >= BAT_HIST_PERIOD_S * 1000 / BAT_SAMPLE_MS) {
      sinceHist = 0;
      hist[histHead] = b.smoothMv;
      histHead = (histHead + 1) % HIST_LEN;
      if (histCount < HIST_LEN) histCount++;
    }
    b.histSeconds = histCount > 0 ? (histCount - 1) * BAT_HIST_PERIOD_S : 0;
    b.chargingValid = histCount > CHARGE_STEPS;
    b.trend3Mv  = b.chargingValid ? histAgo(0) - histAgo(CHARGE_STEPS) : 0;
    b.trend10Valid = histCount > FULL_STEPS;
    b.trend10Mv = b.trend10Valid ? histAgo(0) - histAgo(FULL_STEPS) : 0;
    b.charging = b.chargingValid && b.trend3Mv >= BAT_CHARGE_RISE_MV;
    if (b.charging) b.chargeSeen = true;

    // Events only once the 1-minute smoothing window is full.
    if (b.known && rawCount == BAT_SMOOTH_SAMPLES) {
      // Low thresholds. If several are crossed at once (e.g. boot at 12%),
      // only the most severe is sent; the others are disarmed silently.
      int fire = -1;
      for (int i = 0; i < 4; i++)
        if (b.lowArmed[i] && b.pct <= LOW_PCT[i]) { b.lowArmed[i] = false; fire = i; }
      if (fire >= 0 && n < maxEvents) events[n++] = LOW_NAME[fire];
      for (int i = 0; i < 4; i++)
        if (!b.lowArmed[i] && b.pct >= LOW_PCT[i] + BAT_LOW_REARM_PCT) b.lowArmed[i] = true;

      // Full: charging seen this charge, >= 4.15 V, flat (< 5 mV) over 10 min.
      if (b.fullArmed && b.chargeSeen && b.smoothMv >= BAT_FULL_MIN_MV &&
          b.trend10Valid && abs(b.trend10Mv) < BAT_FULL_FLAT_MV) {
        b.fullArmed = false;
        b.chargeSeen = false;   // this charge is done
        if (n < maxEvents) events[n++] = "full";
      }
      if (!b.fullArmed && b.smoothMv < BAT_FULL_REARM_MV) b.fullArmed = true;
    }
  }

  portENTER_CRITICAL(&mux);
  info = b;
  portEXIT_CRITICAL(&mux);
  return n;
}
