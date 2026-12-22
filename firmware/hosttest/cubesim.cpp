// Host reproduction of offline sessions reaching /cube-sessions (run hosttest/run.sh).
// Uses the firmware's own sessionlog.cpp and sessionsync.cpp; this file only plays the
// parts of main.cpp / net.cpp that call them, in the same order, on simulated time.
#include "Arduino.h"
#include "Preferences.h"
#include "esp_timer.h"
#include "sessionlog.h"
#include "sessionsync.h"
#include "config.h"
#include <cstdlib>
#include <string>

SerialT Serial;
int64_t fakeUs = 0;
std::map<std::string, std::vector<uint8_t>> nvs;
static const char *NVS_FILE = "out/nvs.bin", *DB_FILE = "out/db.json", *DEVICE = "Cubie-TEST";

static void nvsLoad() {
  FILE *f = fopen(NVS_FILE, "rb"); if (!f) return;
  char k[32]; uint32_t n;
  while (fread(k, 32, 1, f) == 1 && fread(&n, 4, 1, f) == 1) { std::vector<uint8_t> v(n); fread(v.data(), 1, n, f); nvs[k] = v; }
  fclose(f);
}
static void nvsSave() {
  FILE *f = fopen(NVS_FILE, "wb");
  for (auto &kv : nvs) { char k[32] = {}; strncpy(k, kv.first.c_str(), 31); fwrite(k, 32, 1, f);
    uint32_t n = kv.second.size(); fwrite(&n, 4, 1, f); fwrite(kv.second.data(), 1, n, f); }
  fclose(f);
}

// POST through the mock server (server.py, written from PROTOCOL.md).
static int mockPost(const char *body, char *resp, size_t cap, void *) {
  FILE *f = fopen("out/req.json", "w"); fputs(body, f); fclose(f);
  printf("  -> POST /cube-sessions %s\n", body);
  std::string cmd = std::string("python3 server.py out/req.json ") + DB_FILE;
  FILE *p = popen(cmd.c_str(), "r");
  int code = 0; fscanf(p, "%d\n", &code);
  size_t n = fread(resp, 1, cap - 1, p); resp[n] = 0;
  while (n && (resp[n - 1] == '\n')) resp[--n] = 0;
  pclose(p);
  printf("  <- %d %s\n", code, resp);
  return code;
}

// ---- main.cpp's session handling, on simulated time ----
static int currentFace = -1;
static int64_t faceSinceUs = 0;
static void acceptFace(int f) {
  int64_t nowUs = esp_timer_get_time();
  LogEntry e;
  if (currentFace >= 0 && logCloseSession(currentFace, faceSinceUs, nowUs, &e))
    printf("  [t=%5.1f s] closed seq %u face %u %u s%s\n", nowUs / 1e6, e.seq, e.face, e.duration,
           (e.flags & LOG_UNDATED) ? " (undated)" : "");
  currentFace = f; faceSinceUs = nowUs;
  logCheckpoint(f, nowUs);
}
static void loopTick() { if (currentFace >= 0) logCheckpointTick(currentFace, faceSinceUs); }

struct Step { double t; char what; int arg; };   // 'f' accept face, 'n' NTP sync, 'u' upload, 'x' power off
static void run(const Step *steps, int n, uint32_t epochAtZero) {
  int i = 0;
  for (fakeUs = 0; i < n; fakeUs += 10000) {   // main loop, 10 ms per pass
    while (i < n && fakeUs >= (int64_t)(steps[i].t * 1e6)) {
      const Step &s = steps[i++];
      if (s.what == 'f') acceptFace(s.arg);
      if (s.what == 'n') logTimeSync(epochAtZero + (uint32_t)(fakeUs / 1000000), "NTP");
      if (s.what == 'u') sessionsUpload(DEVICE, mockPost, nullptr);
      if (s.what == 'x') { printf("  [t=%5.1f s] POWER OFF\n", fakeUs / 1e6); return; }
    }
    loopTick();
  }
}

static int fails = 0;
static void check(bool ok, const char *what) { printf("  %s %s\n", ok ? "PASS" : "FAIL", what); if (!ok) fails++; }

int main(int argc, char **argv) {
  nvsLoad();
  char boot = argv[1][0];
  logBegin();
  const uint32_t E = 1797500000;   // boot B's start epoch
  if (boot == 'A') {   // no clock sync all boot: 3 sessions, power off mid-session
    Step s[] = {{1.5, 'f', 0}, {40, 'f', 2}, {95, 'f', 3}, {130, 'f', 1}, {200, 'x', 0}};
    run(s, 5, 0);
  } else {             // NTP sync, then the session upload (net.cpp's wake order)
    Step s[] = {{1.5, 'f', 4}, {6, 'n', 0}, {7, 'u', 0}, {8, 'x', 0}};
    run(s, 4, E);
    FILE *f = fopen(DB_FILE, "r");
    std::string db; char buf[512]; size_t k;
    if (f) { while ((k = fread(buf, 1, sizeof buf, f)) > 0) db.append(buf, k); fclose(f); }
    int stored = 0, approx = 0;
    for (size_t p = 0; (p = db.find("\"seq\"", p)) != std::string::npos; p++) stored++;
    for (size_t p = 0; (p = db.find("\"approx\": true", p)) != std::string::npos; p++) approx++;
    printf("  server stored %d session(s), %d approximate; cube has %d left (%d undated)\n",
           stored, approx, logCount(), logUndatedCount());
    check(stored == 4, "all 4 offline sessions (3 closed + the one open at power-off) reach the server");
    check(approx == stored, "all of them flagged approximate");
    check(logCount() == 0, "all acked and deleted on the cube");
  }
  nvsSave();
  return fails;
}
