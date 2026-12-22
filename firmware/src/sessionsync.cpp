#include "sessionsync.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int sessionsBody(const LogEntry *e, int n, const char *device, char *out, size_t cap) {
  size_t len = 0;
  int w = snprintf(out, cap, "{\"device\":\"%s\",\"entries\":[", device);
  if (w < 0 || (size_t)w >= cap) return -1;
  len = w;
  for (int i = 0; i < n; i++) {
    w = snprintf(out + len, cap - len, "%s{\"seq\":%lu,\"face\":%u,\"start\":%lu,\"duration\":%lu%s}",
                 i ? "," : "", (unsigned long)e[i].seq, (unsigned)e[i].face, (unsigned long)e[i].start,
                 (unsigned long)e[i].duration, (e[i].flags & LOG_APPROX) ? ",\"approx\":true" : "");
    if (w < 0 || (size_t)w >= cap - len) return -1;
    len += w;
  }
  w = snprintf(out + len, cap - len, "]}");
  if (w < 0 || (size_t)w >= cap - len) return -1;
  return (int)(len + w);
}

// "s" as a JSON string (quotes, backslashes and control characters escaped).
static void jsonStr(char *out, size_t cap, const char *s) {
  size_t n = 0;
  if (cap < 3) { if (cap) out[0] = 0; return; }
  out[n++] = '"';
  for (; *s && n + 8 < cap; s++) {
    unsigned char c = *s;
    if (c == '"' || c == '\\') { out[n++] = '\\'; out[n++] = c; }
    else if (c < 0x20) n += snprintf(out + n, cap - n, "\\u%04x", c);
    else out[n++] = c;
  }
  out[n++] = '"';
  out[n] = 0;
}

int batteryBody(const BatteryBody &b, char *out, size_t cap) {
  char pct[8], face[8], err[24], net[3 * 33 * 2];
  if (b.pct < 0) strcpy(pct, "null"); else snprintf(pct, sizeof pct, "%d", b.pct);
  if (b.face < 0) strcpy(face, "null"); else snprintf(face, sizeof face, "%d", b.face);
  if (b.lastError) snprintf(err, sizeof err, "\"%s\"", b.lastError); else strcpy(err, "null");
  jsonStr(net, sizeof net, b.net ? b.net : "");
  int w = snprintf(out, cap,
                   "{\"device\":\"%s\",\"event\":\"%s\",\"pct\":%s,\"mv\":%d,\"charging\":%s,"
                   "\"face\":%s,\"since\":%lu,\"fw\":\"%s\",\"pending\":%d,\"undated\":%d,"
                   "\"last_error\":%s,\"net\":%s%s}",
                   b.device, b.event, pct, b.mv, b.charging ? "true" : "false", face, (unsigned long)b.since,
                   b.fw, b.pending, b.undated, err, net, b.test ? ",\"test\":true" : "");
  return (w < 0 || (size_t)w >= cap) ? -1 : w;
}

bool sessionsAcked(const char *resp, uint32_t &acked) {
  const char *k = strstr(resp, "\"acked\"");
  if (!k) return false;
  const char *p = strchr(k + 7, ':');
  if (!p) return false;
  p++;
  while (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r' || *p == '"') p++;
  if (*p < '0' || *p > '9') return false;
  acked = strtoul(p, nullptr, 10);
  return true;
}

#include "config.h"
#include <Arduino.h>

UploadResult sessionsUpload(const char *device, SessionsPost post, void *ctx) {
  static LogEntry batch[SESSION_BATCH];
  static char body[96 + SESSION_BATCH * 100];
  static char resp[256];
  UploadResult r = {0, 0, 0};
  for (int round = 0; round < LOG_CAPACITY / SESSION_BATCH + 2; round++) {
    int n = logCopyUploadable(batch, SESSION_BATCH);
    if (n == 0) break;
    if (sessionsBody(batch, n, device, body, sizeof body) < 0) { Serial.println("[net] session batch too big"); r.code = SESSIONS_BAD_REPLY; break; }
    resp[0] = 0;
    r.code = post(body, resp, sizeof resp, ctx);
    if (r.code == 401) { Serial.println("[net] POST /cube-sessions -> 401: bad cube key"); break; }
    if (r.code != 200) {
      Serial.printf("[net] POST /cube-sessions (%d entries) -> %d %s; will retry on the next wake\n", n, r.code, resp);
      break;
    }
    uint32_t acked;
    if (!sessionsAcked(resp, acked)) {
      Serial.printf("[net] /cube-sessions 200 without \"acked\": %s (nothing deleted)\n", resp);
      r.code = SESSIONS_BAD_REPLY;
      break;
    }
    r.sent += n;
    uint32_t removed = logAck(acked);
    r.deleted += removed;
    Serial.printf("[net] POST /cube-sessions seq %lu-%lu -> 200, acked %lu, deleted %lu, %d left\n",
                  (unsigned long)batch[0].seq, (unsigned long)batch[n - 1].seq, (unsigned long)acked,
                  (unsigned long)removed, logCount());
    if (removed == 0) break;   // no progress: don't loop on the same batch
  }
  int waiting = logUndatedCount();
  if (waiting) Serial.printf("[net] %d undated session(s) kept until a clock sync\n", waiting);
  return r;
}
