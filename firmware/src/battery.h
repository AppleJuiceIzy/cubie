// Battery estimation (voltage only): smoothing, %, charging/full detection, alert events.
#pragma once
#include <Arduino.h>

struct BatteryInfo {
  bool known;          // false: no divider, or reading < 2.5 V (junk)
  int  rawMv;          // last single reading
  int  smoothMv;       // ~1 min moving average
  int  pct;            // from smoothed voltage, -1 if unknown
  int  samples;        // readings in the smoothing window (60 = full)
  bool chargingValid;  // >= 3 min of history, so "charging" means something
  bool charging;       // estimated: smoothed V rose >= 20 mV over 3 min
  int  trend3Mv;       // smoothed V change over 3 min (valid if chargingValid)
  bool trend10Valid;
  int  trend10Mv;      // smoothed V change over 10 min
  int  histSeconds;    // how much trend history exists
  bool chargeSeen;     // charging detected earlier in this charge (needed for "full")
  bool lowArmed[4];    // low20, low15, low10, low5
  bool fullArmed;
};

void batteryBegin();

// Call every loop. Samples once per second. Writes the names of events that
// fired ("low20".."low5", "full") into `events`; returns how many.
int batteryUpdate(const char *events[], int maxEvents);

// Thread-safe copy (the network task reads this for heartbeats).
BatteryInfo batteryInfo();
