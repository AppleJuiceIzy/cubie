// Wi-Fi: battery alerts (PROTOCOL.md "Battery alerts v1") and session sync (v1.2).
// Everything Wi-Fi runs in its own FreeRTOS task: the setup portal, connecting
// (WiFiMulti, up to 3 networks), NTP, HTTPS POSTs, session upload and retries.
// Wi-Fi is off except during a wake.
#pragma once
#include <Arduino.h>

void netBegin();   // starts the task; it opens the portal first if nothing is saved

// Queue an alert ("low20".."low5", "full"). Retried every 2 min, up to 5 tries.
// test = serial F: the POST carries "test": true.
void netQueueAlert(const char *event, int pct, int mv, bool charging, bool test = false);
// Queue a heartbeat = one Wi-Fi wake (session upload, then battery + health read at send
// time). Never retried. forced = asked for (shake, serial U): LED + buzz feedback.
void netQueueHeartbeat(bool forced = false);

// Sync feedback (forced syncs, or all of them with SYNC_FEEDBACK_ALL).
enum SyncResult : uint8_t { SYNC_NONE, SYNC_OK, SYNC_NO_WIFI, SYNC_BAD_KEY, SYNC_NO_INTERNET, SYNC_SERVER_ERROR };
bool netSyncBusy();               // a sync with feedback is trying right now
SyncResult netPopSyncResult();    // its result, once (SYNC_NONE if nothing new)

// Shake on face 5 / serial E: open the setup portal pre-filled with what's saved; blank
// fields keep their value, nothing is wiped. false if it's already open or opening.
bool netOpenPortal();
bool netPortalOpen();

// Implemented in main.cpp (thread-safe): face up now (-1 = none yet) and when it
// was accepted (esp_timer microseconds). Read by the Wi-Fi task for "face"/"since".
void cubeFaceStatus(int &face, int64_t &sinceUs);

// 0x06 / serial W: forget all Wi-Fi networks and the key, then reboot into the portal (wipes).
void netForgetAndReboot();

void netPrintStatus();
