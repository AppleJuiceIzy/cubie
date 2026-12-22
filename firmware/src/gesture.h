// Gestures (the cube has no button). Pure logic on accel samples, host-testable.
#pragma once
#include <stdint.h>

// Shake = SHAKE_JOLTS jolts within SHAKE_WINDOW_MS. A jolt is |a| rising above SHAKE_G;
// it re-arms once |a| drops below SHAKE_REARM_G and SHAKE_MIN_GAP_MS has passed, so one
// slam (with its ringing) counts once. After a shake, nothing for SHAKE_COOLDOWN_MS.
// Call for every IMU sample (g units, any axes). Returns true once per shake.
bool shakeUpdate(float ax, float ay, float az, uint32_t nowMs);
