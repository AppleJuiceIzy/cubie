// Host tests: /cube-battery body (checked as real JSON by check_battery.py), "acked"
// parsing, and the shake detector on synthetic accel traces. Firmware code, host shims.
#include "Arduino.h"
#include "Preferences.h"
#include "esp_timer.h"
#include "sessionsync.h"
#include "gesture.h"
#include "config.h"
#include <cmath>
#include <functional>

SerialT Serial;
int64_t fakeUs = 0;
std::map<std::string, std::vector<uint8_t>> nvs;
static int fails = 0;
static void check(bool ok, const char *what) { printf("  %s %s\n", ok ? "PASS" : "FAIL", what); if (!ok) fails++; }

// Feed 200 Hz samples of |a| = mag(t) (direction doesn't matter); count shakes.
static int shakes(double seconds, std::function<double(double)> mag) {
  static uint32_t base = 100000;
  base += 100000;   // each case starts well clear of the previous one's cooldown
  int n = 0;
  for (int i = 0; i < seconds * 200; i++) {
    double t = i / 200.0;
    if (shakeUpdate(0, 0, (float)mag(t), base + (uint32_t)(t * 1000))) n++;
  }
  return n;
}
// A jolt: 40 ms bump to `peak` g around time t0, with 5 ms of ringing above 2 g after it.
static double bump(double t, double t0, double peak) {
  double d = t - t0;
  if (d >= 0 && d < 0.040) return 1.0 + (peak - 1.0) * sin(M_PI * d / 0.040);
  if (d >= 0.045 && d < 0.050) return 1.0 + (peak - 1.0) * 0.8;   // ringing: must not count as another jolt
  return 1.0;
}

int main() {
  // ---- /cube-battery body: printed for check_battery.py ----
  const char *errs[] = {nullptr, "no_wifi", "bad_key", "no_internet", "server_error", "no_clock"};
  const char *nets[] = {"Home", "Cafe's \"5G\" \\ net\t", "", "ABCDEFGHIJKLMNOPQRSTUVWXYZ012345"};
  FILE *f = fopen("out/battery.txt", "w");
  for (int i = 0; i < 6; i++) {
    BatteryBody b = {};
    b.device = "Cubie-TEST"; b.event = i == 5 ? "low20" : "heartbeat"; b.fw = FW_VERSION;
    b.lastError = errs[i]; b.net = nets[i % 4];
    b.pct = i == 1 ? -1 : 57; b.mv = 3890; b.face = i == 2 ? -1 : 3; b.since = 1797500000;
    b.pending = 4; b.undated = 1; b.charging = i == 3; b.test = i == 5;
    char out[512];
    int n = batteryBody(b, out, sizeof out);
    check(n > 0, "battery body fits");
    fprintf(f, "%s\n", out);
  }
  fclose(f);

  // ---- "acked" parsing ----
  uint32_t a = 0;
  check(sessionsAcked("{\"ok\":true,\"acked\":83}", a) && a == 83, "acked as a number");
  check(sessionsAcked("{\"ok\": true, \"acked\": \"84\"}", a) && a == 84, "acked as a string");
  check(!sessionsAcked("{\"ok\":true}", a), "no acked -> not parsed (nothing deleted)");
  check(!sessionsAcked("{\"acked\":null}", a), "acked null -> not parsed");

  // ---- shake ----
  check(shakes(3, [](double t) { return bump(t, 0.5, 2.6) + bump(t, 0.9, 2.6) - 1 + bump(t, 1.3, 2.6) - 1; }) == 1,
        "3 jolts over 2 g in 0.8 s = one shake");
  check(shakes(3, [](double t) { return bump(t, 0.5, 2.6) + bump(t, 1.0, 2.6) - 1; }) == 0, "2 jolts = no shake");
  check(shakes(4, [](double t) { return bump(t, 0.5, 2.6) + bump(t, 1.3, 2.6) - 1 + bump(t, 2.1, 2.6) - 1; }) == 0,
        "3 jolts spread over 1.6 s = no shake");
  check(shakes(3, [](double t) { return bump(t, 0.5, 1.9) + bump(t, 0.8, 1.9) - 1 + bump(t, 1.1, 1.9) - 1; }) == 0,
        "3 bumps of 1.9 g (a firm flip) = no shake");
  check(shakes(3, [](double t) { return bump(t, 0.5, 3.5); }) == 0, "one hard slam with ringing = no shake");
  check(shakes(7, [](double t) { double m = 1; for (int k = 0; k < 19; k++) m += bump(t, 0.5 + k * 0.25, 2.8) - 1; return m; }) == 2,
        "4.5 s of continuous shaking = 2 shakes (2 s cooldown between), not 6");
  return fails;
}
