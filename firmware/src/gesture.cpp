#include "gesture.h"
#include "config.h"
#include <math.h>

static uint32_t jolts[SHAKE_JOLTS];
static int nJolts = 0;
static bool armed = true;
static uint32_t lastJolt = 0, cooldownUntil = 0;
static bool started = false;

bool shakeUpdate(float ax, float ay, float az, uint32_t nowMs) {
  float mag = sqrtf(ax * ax + ay * ay + az * az);
  if (started && (int32_t)(nowMs - cooldownUntil) < 0) { armed = mag < SHAKE_REARM_G; return false; }
  if (!armed) {
    if (mag < SHAKE_REARM_G && nowMs - lastJolt >= SHAKE_MIN_GAP_MS) armed = true;
    return false;
  }
  if (mag <= SHAKE_G) return false;
  armed = false;
  lastJolt = nowMs;
  // keep only jolts inside the window, then add this one
  int k = 0;
  for (int i = 0; i < nJolts; i++) if (nowMs - jolts[i] <= SHAKE_WINDOW_MS) jolts[k++] = jolts[i];
  nJolts = k;
  jolts[nJolts++] = nowMs;
  if (nJolts < SHAKE_JOLTS) return false;
  nJolts = 0;
  started = true;
  cooldownUntil = nowMs + SHAKE_COOLDOWN_MS;
  return true;
}
