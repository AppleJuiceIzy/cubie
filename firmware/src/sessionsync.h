// Wi-Fi wire formats (PROTOCOL.md): the /cube-sessions upload and the /cube-battery body,
// kept free of Wi-Fi code so the host test (hosttest/) runs exactly what the firmware sends.
#pragma once
#include <stddef.h>
#include <stdint.h>
#include "sessionlog.h"

// Build the POST /cube-sessions body for n entries. Returns its length, or -1 if it
// doesn't fit in cap.
int sessionsBody(const LogEntry *e, int n, const char *device, char *out, size_t cap);

// Parse "acked" from a 200 response body. Accepts a number or a numeric string.
bool sessionsAcked(const char *resp, uint32_t &acked);

// POST /cube-battery body. pct < 0 -> null; face < 0 -> null; lastError nullptr -> null.
struct BatteryBody {
  const char *device, *event, *fw, *lastError, *net;
  int pct, mv, face, pending, undated;
  uint32_t since;
  bool charging, test;
};
int batteryBody(const BatteryBody &b, char *out, size_t cap);

// POST hook: send body to /cube-sessions, fill resp, return the HTTP status (< 0 = no reply).
typedef int (*SessionsPost)(const char *body, char *resp, size_t respCap, void *ctx);

#define SESSIONS_BAD_REPLY 600   // UploadResult.code: a 200 without a usable "acked"

struct UploadResult {
  int sent;        // entries in successful POSTs
  int deleted;     // entries deleted after acks
  int code;        // last HTTP status (0 = nothing to send, < 0 = no reply, SESSIONS_BAD_REPLY)
};

// Upload every dated, un-acked entry in batches of SESSION_BATCH; on 200 delete seq <= acked.
// Stops at the first failure.
UploadResult sessionsUpload(const char *device, SessionsPost post, void *ctx);
