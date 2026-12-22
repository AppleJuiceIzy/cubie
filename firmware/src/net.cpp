#include "net.h"
#include "config.h"
#include "battery.h"
#include "ble.h"
#include "sessionlog.h"
#include "sessionsync.h"
#include "facecolors.h"
#include <WiFi.h>
#include <WiFiMulti.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <WiFiManager.h>
#include <Preferences.h>
#include <esp_sntp.h>
#include <time.h>

struct NetReq {
  bool heartbeat;
  bool forced;        // asked for (shake, serial U, portal save): LED + buzz feedback
  char event[12];     // "heartbeat" needs 10
  int16_t pct;        // -1 = unknown (sent as null)
  uint16_t mv;
  bool charging;
  bool test;          // serial F: adds "test": true
};

struct Pending {
  bool used;
  NetReq r;
  uint8_t tries;
  uint32_t due;
};

static const int MAX_PENDING = 16;
static Pending pending[MAX_PENDING];
static QueueHandle_t queue = nullptr;
static volatile bool forgetRequested = false, portalRequested = false;

// Credentials: only the net task touches these Strings.
static String ssids[WIFI_MAX_NETWORKS], passes[WIFI_MAX_NETWORKS], cubeKey;
// Status for netPrintStatus() (read from loop): plain flags and fixed buffers.
static volatile bool haveCreds = false, portalOpen = false, keySaved = false, syncBusy = false;
static volatile uint8_t syncResult = SYNC_NONE;   // set by the net task, taken by loop
static char statusSsids[WIFI_MAX_NETWORKS][33];
static char netUsed[33] = "";                     // network joined on the last wake

// last_error (PROTOCOL.md): the outcome of the last sync. Worst wins within one wake.
enum NetErr : uint8_t { E_NONE, E_NO_CLOCK, E_SERVER, E_NO_INTERNET, E_BAD_KEY, E_NO_WIFI };
static const char *ERR_NAMES[] = {nullptr, "no_clock", "server_error", "no_internet", "bad_key", "no_wifi"};
static volatile uint8_t lastErr = E_NONE;          // last completed sync

static const char *NS = "cubenet";
// Network 1 keeps the v1.1 keys, so cubes set up on 1.1.0 don't need the portal again.
static const char *SSID_KEYS[WIFI_MAX_NETWORKS] = {"ssid", "ssid2", "ssid3"};
static const char *PASS_KEYS[WIFI_MAX_NETWORKS] = {"pass", "pass2", "pass3"};

// ---------------- credentials in NVS ----------------
static void updateStatus() {
  haveCreds = false;
  for (int i = 0; i < WIFI_MAX_NETWORKS; i++) {
    strlcpy(statusSsids[i], ssids[i].c_str(), sizeof(statusSsids[i]));
    if (ssids[i].length()) haveCreds = true;
  }
  keySaved = cubeKey.length() > 0;
}

static void loadCreds() {
  Preferences p;
  p.begin(NS, true);
  for (int i = 0; i < WIFI_MAX_NETWORKS; i++) {
    ssids[i] = p.getString(SSID_KEYS[i], "");
    passes[i] = p.getString(PASS_KEYS[i], "");
  }
  cubeKey = p.getString("key", "");
  p.end();
  updateStatus();
}

static void saveCreds() {
  Preferences p;
  p.begin(NS, false);
  for (int i = 0; i < WIFI_MAX_NETWORKS; i++) {
    p.putString(SSID_KEYS[i], ssids[i]);
    p.putString(PASS_KEYS[i], passes[i]);
  }
  p.putString("key", cubeKey);
  p.end();
  updateStatus();
}

// Every WiFi.mode() goes through here. ESP32-C3 Super Mini fix: its antenna layout
// makes full tx power unreliable (AP not visible, flaky joins), so drop to 8.5 dBm
// right after each mode change. Tx power can't be set while Wi-Fi is off.
static void wifiMode(wifi_mode_t m) {
  WiFi.mode(m);
  if (m != WIFI_OFF) WiFi.setTxPower(WIFI_TX_POWER);
}

static void wifiOff() {
  sntp_stop();
  WiFi.disconnect(true);
  wifiMode(WIFI_OFF);
}

static void doForget() {
  Serial.println("[net] forgetting Wi-Fi networks and cube key, rebooting into the setup portal");
  Preferences p;
  p.begin(NS, false);
  p.clear();
  p.end();
  // Also erase anything WiFiManager left in the Wi-Fi driver's own NVS config.
  wifiMode(WIFI_STA);
  vTaskDelay(pdMS_TO_TICKS(200));
  WiFi.disconnect(true, true);
  wifiMode(WIFI_OFF);
  Serial.flush();
  vTaskDelay(pdMS_TO_TICKS(300));
  ESP.restart();
}

static void queueReq(const NetReq &r);

// ---------------- setup portal (non-blocking, inside this task) ----------------
// Pre-filled with what's saved; a blank field keeps the saved value. Used for first setup
// (nothing saved) and from the shake-on-face-5 gesture / serial E (nothing is wiped).
// The key and passwords are never put in the page (the portal AP is open): their fields
// say "saved" and stay blank unless you type a new one.

// Exposes what was typed into WiFiManager's own network fields.
class CubieWM : public WiFiManager {
 public:
  String typedSsid() const { return _ssid; }
  String typedPass() const { return _pass; }
};

static String htmlEsc(const String &in) {
  String o;
  for (char c : in) {
    if (c == '&') o += "&amp;"; else if (c == '<') o += "&lt;"; else if (c == '>') o += "&gt;";
    else if (c == '\'') o += "&#39;"; else if (c == '"') o += "&quot;"; else o += c;
  }
  return o;
}

static void runPortal() {
  const bool editing = haveCreds || cubeKey.length();
  if (editing) Serial.printf("[net] setup portal \"%s\" open for %d min: everything saved is kept, blank fields keep their value\n",
                             PORTAL_NAME, PORTAL_TIMEOUT_S / 60);
  else Serial.printf("[net] no Wi-Fi saved: portal \"%s\" open for %d min (join it from your phone)\n",
                     PORTAL_NAME, PORTAL_TIMEOUT_S / 60);
  CubieWM wm;
  wm.setDebugOutput(false);

  // Strings the parameters point at must outlive them: declare first.
  String note = "<p>";
  if (editing) {
    note += "Saved: ";
    for (int i = 0; i < WIFI_MAX_NETWORKS; i++)
      if (ssids[i].length()) note += "Wi-Fi " + String(i + 1) + " <b>" + htmlEsc(ssids[i]) + "</b>, ";
    note += keySaved ? "cube key." : "no cube key.";
    note += "<br/>Leave any field blank to keep what's saved.";
  } else {
    note += "Pick your Wi-Fi above, then paste the cube key from the web app's settings.";
  }
  note += "</p>";
  String keyAttr = keySaved ? "placeholder='saved, ends ..." + htmlEsc(cubeKey.substring(max(0, (int)cubeKey.length() - 4))) + "'"
                            : "placeholder='from the web app settings'";
  String passAttr[WIFI_MAX_NETWORKS];
  String nameVal[WIFI_MAX_NETWORKS];
  for (int i = 1; i < WIFI_MAX_NETWORKS; i++) {
    passAttr[i] = String("type='password'") + (passes[i].length() ? " placeholder='saved'" : "");
    nameVal[i] = htmlEsc(ssids[i]);
  }

  WiFiManagerParameter noteParam(note.c_str());
  WiFiManagerParameter keyParam("cubekey", "Cube key", "", 128, keyAttr.c_str());
  WiFiManagerParameter ssid2Param("ssid2", "Wi-Fi 2 name", nameVal[1].c_str(), 96);
  WiFiManagerParameter pass2Param("pass2", "Wi-Fi 2 password", "", 64, passAttr[1].c_str());
  WiFiManagerParameter ssid3Param("ssid3", "Wi-Fi 3 name", nameVal[2].c_str(), 96);
  WiFiManagerParameter pass3Param("pass3", "Wi-Fi 3 password", "", 64, passAttr[2].c_str());
  wm.addParameter(&noteParam);
  wm.addParameter(&keyParam);
  wm.addParameter(&ssid2Param);
  wm.addParameter(&pass2Param);
  wm.addParameter(&ssid3Param);
  wm.addParameter(&pass3Param);
  const char *menu[] = {"wifi", "exit"};
  wm.setMenu(menu, 2);
  wm.setConfigPortalBlocking(false);
  wm.setConfigPortalTimeout(0);   // we run our own fixed 10-min countdown below
  wm.setConnectTimeout(WIFI_CONNECT_MS / 1000);
  wm.setSaveConnectTimeout(WIFI_CONNECT_MS / 1000);
  // Every Save ends the portal, even if the test connection fails or network 1 was left
  // blank: we merge the fields ourselves (blank = keep) and the next sync shows the result.
  wm.setBreakAfterConfig(true);
  bool saved = false;
  wm.setSaveConfigCallback([&saved]() { saved = true; });
  // Runs right after WiFiManager's own WiFi.mode() + softAP(): apply the tx power fix to the AP.
  wm.setAPCallback([](WiFiManager *) { WiFi.setTxPower(WIFI_TX_POWER); });
  portalOpen = true;
  wm.startConfigPortal(PORTAL_NAME);

  const uint32_t t0 = millis();
  uint32_t lastMinute = 0;
  for (;;) {
    uint32_t elapsed = millis() - t0;
    wm.process();
    if (saved) {
      String newName[WIFI_MAX_NETWORKS] = {wm.typedSsid(), ssid2Param.getValue(), ssid3Param.getValue()};
      String newPass[WIFI_MAX_NETWORKS] = {wm.typedPass(), pass2Param.getValue(), pass3Param.getValue()};
      for (int i = 0; i < WIFI_MAX_NETWORKS; i++) {
        if (newName[i].length() > 32) {
          Serial.printf("[net] Wi-Fi %d name longer than 32 characters: kept the saved one\n", i + 1);
          continue;
        }
        if (newName[i].length() == 0) {          // blank name: keep the network...
          if (ssids[i].length() && newPass[i].length()) passes[i] = newPass[i];   // ...but take a new password
          continue;
        }
        bool same = newName[i] == ssids[i];
        ssids[i] = newName[i];
        if (newPass[i].length()) passes[i] = newPass[i];
        else if (!same) passes[i] = "";         // a new network with no password: an open one
      }
      String newKey = keyParam.getValue();
      newKey.trim();
      if (newKey.length()) cubeKey = newKey;
      saveCreds();
      Serial.print("[net] saved: Wi-Fi");
      for (int i = 0; i < WIFI_MAX_NETWORKS; i++) if (statusSsids[i][0]) Serial.printf(" \"%s\"", statusSsids[i]);
      Serial.println(keySaved ? ", cube key" : ", but NO cube key (POSTs will get 401)");
      if (wm.getConfigPortalActive()) wm.stopConfigPortal();   // WiFiManager may have closed it already
      NetReq r = {};
      r.heartbeat = true; r.forced = true;
      strcpy(r.event, "heartbeat");
      queueReq(r);   // sync right away, with feedback, so you see if the new settings work
      break;
    }
    if (!wm.getConfigPortalActive()) {
      Serial.println("[net] setup portal closed from the page: nothing changed");
      break;
    }
    if (elapsed >= PORTAL_TIMEOUT_S * 1000UL) {
      wm.stopConfigPortal();
      Serial.println("[net] setup portal timed out: nothing changed");
      break;
    }
    if (elapsed / 60000 != lastMinute) {
      lastMinute = elapsed / 60000;
      Serial.printf("[net] setup portal \"%s\" open, %lu min left\n", PORTAL_NAME,
                    (unsigned long)(PORTAL_TIMEOUT_S / 60 - lastMinute));
    }
    if (forgetRequested) { wm.stopConfigPortal(); break; }
    vTaskDelay(pdMS_TO_TICKS(10));
  }
  portalOpen = false;
  wifiOff();
}

// ---------------- Wi-Fi wake ----------------
// WiFiMulti scans and joins whichever saved network is strongest. ~10 s budget overall
// (a scan already in progress when the budget runs out is allowed to finish).
static bool wifiConnect() {
  WiFi.persistent(false);
  wifiMode(WIFI_STA);
  WiFiMulti multi;
  for (int i = 0; i < WIFI_MAX_NETWORKS; i++)
    if (ssids[i].length()) multi.addAP(ssids[i].c_str(), passes[i].length() ? passes[i].c_str() : nullptr);

  uint32_t t0 = millis();
  while (millis() - t0 < WIFI_CONNECT_MS) {
    uint32_t left = WIFI_CONNECT_MS - (millis() - t0);
    if (multi.run(left) == WL_CONNECTED) {
      strlcpy(netUsed, WiFi.SSID().c_str(), sizeof netUsed);
      Serial.printf("[net] Wi-Fi \"%s\" connected in %lu ms\n", netUsed, (unsigned long)(millis() - t0));
      return true;
    }
    vTaskDelay(pdMS_TO_TICKS(200));
  }
  Serial.println("[net] no saved Wi-Fi network in range (10 s timeout)");
  return false;
}

// NTP on every wake. Counts as a TIME_SYNC for the session log.
static volatile bool ntpDone = false;
static void onNtpSync(struct timeval *) { ntpDone = true; }

static bool ntpSync() {
  ntpDone = false;
  sntp_set_time_sync_notification_cb(onNtpSync);
  configTime(0, 0, NTP_SERVER);   // restarts SNTP, so this is a fresh sync, not the old clock
  uint32_t t0 = millis();
  while (!ntpDone && millis() - t0 < NTP_TIMEOUT_MS) vTaskDelay(pdMS_TO_TICKS(50));
  time_t now = time(nullptr);
  if (!ntpDone || now < 1700000000) {
    Serial.println("[net] NTP sync failed (5 s timeout)");
    return false;
  }
  logTimeSync((uint32_t)now, "NTP");
  return true;
}

// POST JSON to {API_BASE}{path}. Returns the HTTP status (< 0 = connection/TLS error).
static int httpPost(const char *path, const String &body, String &resp) {
  WiFiClientSecure client;
  client.setInsecure();
  HTTPClient http;
  http.setConnectTimeout(10000);
  http.setTimeout(10000);
  if (!http.begin(client, String(API_BASE) + path)) { resp = "bad URL"; return -100; }
  http.addHeader("Content-Type", "application/json");
  http.addHeader("X-Cube-Key", cubeKey);
  int code = http.POST((uint8_t *)body.c_str(), body.length());
  resp = code > 0 ? http.getString() : http.errorToString(code);
  http.end();
  return code;
}

// HTTP status -> last_error. 2xx = fine; 401 = bad key; no reply = no internet; anything
// else (5xx, other 4xx, a 200 we can't use) = server error.
static NetErr errFor(int code) {
  if (code >= 200 && code < 300) return E_NONE;
  if (code == 401) return E_BAD_KEY;
  if (code < 0) return E_NO_INTERNET;
  return E_SERVER;
}
static void worst(uint8_t &err, NetErr e) {
  // bad_key > no_internet > server_error > no_clock (no_wifi ends a wake before any of these)
  if (e > err) err = e;
}

static int postBattery(const NetReq &r, uint8_t reportErr) {
  // face/since as they are now (sent right after NTP, so the clock is usually synced)
  int face; int64_t sinceUs;
  cubeFaceStatus(face, sinceUs);
  BatteryBody bb = {};
  bb.device = bleName(); bb.event = r.event; bb.fw = FW_VERSION;
  bb.lastError = ERR_NAMES[reportErr]; bb.net = netUsed;
  bb.pct = r.pct; bb.mv = r.mv; bb.charging = r.charging; bb.test = r.test;
  bb.face = face;
  bb.since = (face >= 0 && logTimeSynced()) ? logBootEpoch() + (uint32_t)(sinceUs / 1000000LL) : 0;
  bb.pending = logCount(); bb.undated = logUndatedCount();
  char body[512];
  batteryBody(bb, body, sizeof body);
  String resp;
  int code = httpPost("/cube-battery", body, resp);
  uint32_t colors[CUSTOM_FACES];
  if (code == 200 && parseFaceColors(resp, colors)) faceColorsOffer(colors);   // applied by loop()
  if (resp.length() > 80) resp = resp.substring(0, 80) + "...";
  Serial.printf("[net] POST /cube-battery %s -> %d %s\n", body, code, resp.c_str());
  return code;
}

static int postSessions(const char *body, char *resp, size_t cap, void *) {
  String r;
  int code = httpPost("/cube-sessions", String(body), r);
  strlcpy(resp, r.c_str(), cap);
  return code;
}

static void failed(Pending &p, const char *why) {
  if (p.r.heartbeat) {
    Serial.printf("[net] heartbeat not sent (%s); heartbeats aren't retried\n", why);
    p.used = false;
    return;
  }
  p.tries++;
  if (p.tries >= ALERT_MAX_TRIES) {
    Serial.printf("[net] alert %s dropped after %d tries (%s)\n", p.r.event, p.tries, why);
    p.used = false;
  } else {
    p.due = millis() + ALERT_RETRY_MS;
    Serial.printf("[net] alert %s failed (%s), retry %d/%d in 2 min\n", p.r.event, why, p.tries + 1, ALERT_MAX_TRIES);
  }
}

static void addPending(const NetReq &r) {
  // One heartbeat per wake is enough: merge (keeping "forced") instead of sending two.
  if (r.heartbeat)
    for (auto &p : pending)
      if (p.used && p.r.heartbeat) { p.r.forced |= r.forced; p.due = millis(); return; }
  for (auto &p : pending)
    if (!p.used) { p.used = true; p.r = r; p.tries = 0; p.due = millis(); return; }
  Serial.printf("[net] queue full, dropped %s\n", r.event);
}

static bool isDue(const Pending &p, uint32_t now) { return p.used && (int32_t)(now - p.due) >= 0; }

static void finishSync(bool feedback, uint8_t err) {
  lastErr = err;
  if (!feedback) return;
  SyncResult r = SYNC_OK;   // no_clock: data went through, only the dating waits
  if (err == E_NO_WIFI) r = SYNC_NO_WIFI;
  else if (err == E_BAD_KEY) r = SYNC_BAD_KEY;
  else if (err == E_NO_INTERNET) r = SYNC_NO_INTERNET;
  else if (err == E_SERVER) r = SYNC_SERVER_ERROR;
  syncResult = r;
  syncBusy = false;
}

// One Wi-Fi wake: connect, NTP, session upload, battery POSTs (with health), Wi-Fi off.
// Sessions go first so "pending"/"undated" in the battery POST describe the cube after the upload.
static void wake() {
  uint32_t now = millis();
  bool any = false, feedback = SYNC_FEEDBACK_ALL;
  for (auto &p : pending) if (isDue(p, now)) { any = true; if (p.r.forced) feedback = true; }
  if (!any) return;
  if (feedback) syncBusy = true;

  if (!haveCreds || !wifiConnect()) {
    const char *why = haveCreds ? "no Wi-Fi" : "no Wi-Fi saved";
    for (auto &p : pending) if (isDue(p, now)) failed(p, why);
    if (haveCreds) wifiOff();
    finishSync(feedback, E_NO_WIFI);
    return;
  }

  const uint8_t prevErr = lastErr;
  uint8_t err = E_NONE;
  if (!ntpSync()) worst(err, E_NO_CLOCK);

  UploadResult u = sessionsUpload(bleName(), postSessions, nullptr);
  if (u.code == SESSIONS_BAD_REPLY) worst(err, E_SERVER);
  else if (u.code != 0) worst(err, errFor(u.code));
  if (u.code == 401) Serial.println("[net] bad cube key: shake with the eyes face up (or serial E) to re-enter it");
  else if (u.code == 0 && logCount() == 0) Serial.println("[net] no sessions to upload");

  for (auto &p : pending) {
    if (!isDue(p, now)) continue;
    if (p.r.heartbeat) {   // battery as it is now
      BatteryInfo b = batteryInfo();
      p.r.pct = b.known ? b.pct : -1;
      p.r.mv = b.known ? b.smoothMv : 0;
      p.r.charging = b.charging;
    }
    // last_error: this wake's problem so far, else how the previous sync ended
    int code = postBattery(p.r, err != E_NONE ? err : prevErr);
    worst(err, errFor(code));
    if (code >= 200 && code < 300) p.used = false;
    else if (code == 401) { Serial.println("[net] 401: bad cube key (shake with the eyes face up, or serial E)"); p.used = false; }
    else if (code >= 400 && code < 500) { Serial.printf("[net] %d: rejected, not retrying\n", code); p.used = false; }
    else failed(p, code < 0 ? "connection/TLS error" : "server error");
  }

  wifiOff();
  finishSync(feedback, err);
  Serial.printf("[net] Wi-Fi off (sync %s)\n", err == E_NONE ? "OK" : ERR_NAMES[err]);
}

static void netTask(void *) {
  wifiMode(WIFI_OFF);
  loadCreds();
  if (!haveCreds) runPortal();
  else netPrintStatus();

  for (;;) {
    if (forgetRequested) doForget();
    if (portalRequested) { portalRequested = false; runPortal(); }
    NetReq r;
    if (xQueueReceive(queue, &r, pdMS_TO_TICKS(500)) == pdTRUE) {
      addPending(r);
      while (xQueueReceive(queue, &r, 0) == pdTRUE) addPending(r);
    }
    wake();
  }
}

// ---------------- API (called from loop) ----------------
void netBegin() {
  queue = xQueueCreate(16, sizeof(NetReq));
  // Same priority as loop(): round-robin, so the TLS handshake can't starve face detection.
  xTaskCreate(netTask, "net", 12288, nullptr, 1, nullptr);
}

static void queueReq(const NetReq &r) {
  if (xQueueSend(queue, &r, 0) != pdTRUE) Serial.printf("[net] queue full, dropped %s\n", r.event);
}

void netQueueAlert(const char *event, int pct, int mv, bool charging, bool test) {
  NetReq r = {};
  r.heartbeat = false;
  r.forced = test;   // serial F is asked for: show the result
  strncpy(r.event, event, sizeof(r.event) - 1);
  r.pct = pct; r.mv = mv; r.charging = charging; r.test = test;
  queueReq(r);
}

void netQueueHeartbeat(bool forced) {
  NetReq r = {};
  r.heartbeat = true;
  r.forced = forced;
  strcpy(r.event, "heartbeat");
  queueReq(r);
}

void netForgetAndReboot() { forgetRequested = true; }

bool netOpenPortal() {
  if (portalOpen || portalRequested) return false;
  portalRequested = true;
  return true;
}

bool netPortalOpen() { return portalOpen || portalRequested; }
bool netSyncBusy() { return syncBusy; }
SyncResult netPopSyncResult() { return (SyncResult)__atomic_exchange_n(&syncResult, (uint8_t)SYNC_NONE, __ATOMIC_ACQ_REL); }

void netPrintStatus() {
  if (portalOpen) { Serial.printf("[net] setup portal \"%s\" is open\n", PORTAL_NAME); return; }
  if (!haveCreds) { Serial.println("[net] no Wi-Fi saved (W reboots into the setup portal)"); return; }
  Serial.print("[net] saved Wi-Fi:");
  for (int i = 0; i < WIFI_MAX_NETWORKS; i++) if (statusSsids[i][0]) Serial.printf(" \"%s\"", statusSsids[i]);
  Serial.printf("; cube key %s; API %s\n", keySaved ? "saved" : "MISSING", API_BASE);
  Serial.printf("[net] last sync: %s%s%s%s\n", lastErr == E_NONE ? "OK (or none yet)" : ERR_NAMES[lastErr],
                netUsed[0] ? " via \"" : "", netUsed, netUsed[0] ? "\"" : "");
}
