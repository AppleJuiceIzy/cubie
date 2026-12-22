#include "sessionlog.h"
#include "config.h"
#include <Preferences.h>
#include <esp_timer.h>

// Entries live in RAM oldest-first and are persisted as one blob after every
// change. When full, the oldest entry is dropped (ring behaviour).
//
// Invariant: undated entries are always a suffix of the log (by seq). A boot that
// syncs dates everything older, and once synced every new entry is dated. So DUMP,
// upload and ACK can simply stop at the first undated entry.
static Preferences prefs;
static LogEntry entries[LOG_CAPACITY];
static int count = 0;
static uint32_t nextSeq = 1;            // seq 0 is never used, so ACK 0 deletes nothing
static uint32_t bootCount = 0;
static bool synced = false;
static int64_t bootEpochMs = 0;         // unix epoch ms at uptime 0 (valid once synced)

// Open-session checkpoint, stored as one blob. bootEpochMs = 0: clock wasn't synced.
struct Checkpoint {
  int64_t startMs;       // uptime ms at session start
  int64_t aliveMs;       // uptime ms when last checkpointed
  int64_t bootEpochMs;
  uint32_t boot;
  uint8_t face;
  uint8_t _pad[3];
};
static Checkpoint ck;
static bool ckValid = false;

static SemaphoreHandle_t lock = nullptr;
struct Guard {
  Guard() { xSemaphoreTakeRecursive(lock, portMAX_DELAY); }
  ~Guard() { xSemaphoreGiveRecursive(lock); }
};

static const char *NS = "cubelog";
static const char *KEY_RING = "ring2";  // bump if LogEntry layout changes
static const char *KEY_RING_V1 = "ring1";   // firmware <= 1.5 layout, migrated once
static const char *KEY_SEQ = "seq";
static const char *KEY_BOOT = "boot";
static const char *KEY_OPEN = "open";

static void save() {
  if (count > 0) prefs.putBytes(KEY_RING, entries, count * sizeof(LogEntry));
  else prefs.remove(KEY_RING);
  prefs.putUInt(KEY_SEQ, nextSeq);
}

static void append(const LogEntry &e) {
  if (count == LOG_CAPACITY) {   // full: drop the oldest
    memmove(&entries[0], &entries[1], (LOG_CAPACITY - 1) * sizeof(LogEntry));
    count--;
  }
  entries[count++] = e;
}

static int64_t uptimeMs() { return esp_timer_get_time() / 1000; }

// Firmware <= 1.5 stored {seq, start, duration, face, pending, pad[2]}. Pending entries
// had start = uptime s of the boot that just ended: keep them as undated entries of that boot.
static bool migrateV1() {
  size_t len = prefs.getBytesLength(KEY_RING_V1);
  if (len == 0) return false;
  struct OldEntry { uint32_t seq, start, duration; uint8_t face, pending, _pad[2]; };
  static_assert(sizeof(OldEntry) == sizeof(LogEntry), "migration reads old entries in place");
  if (len % sizeof(OldEntry) == 0 && len <= sizeof(entries)) {
    prefs.getBytes(KEY_RING_V1, entries, len);
    count = len / sizeof(OldEntry);
    for (int i = 0; i < count; i++) {
      OldEntry o; memcpy(&o, &entries[i], sizeof o);
      LogEntry e = {};
      e.seq = o.seq; e.duration = o.duration; e.face = o.face;
      if (o.pending) { e.flags = LOG_UNDATED; e.boot = (uint16_t)(bootCount - 1); e.start = o.start * 1000; }
      else e.start = o.start;   // a real epoch, or 0 if an older firmware already gave up on it
      entries[i] = e;
    }
    Serial.printf("[log] migrated %d session(s) from the old log format\n", count);
  }
  prefs.remove(KEY_RING_V1);
  return true;
}

// Power was lost (or the cube rebooted) with a session open: close it at its last checkpoint.
static bool recoverCheckpoint() {
  if (prefs.getBytesLength(KEY_OPEN) != sizeof(Checkpoint)) return false;
  Checkpoint c;
  prefs.getBytes(KEY_OPEN, &c, sizeof c);
  prefs.remove(KEY_OPEN);
  int64_t durMs = c.aliveMs - c.startMs;
  if (c.face >= FACES || durMs * 1000 < MIN_SESSION_US) {
    Serial.println("[log] previous boot's open session was under 10 s at its last checkpoint: not logged");
    return false;
  }
  LogEntry e = {};
  e.face = c.face;
  e.boot = (uint16_t)c.boot;
  e.duration = (uint32_t)(durMs / 1000);
  if (c.bootEpochMs) e.start = (uint32_t)((c.bootEpochMs + c.startMs) / 1000);
  else { e.flags = LOG_UNDATED; e.start = (uint32_t)c.startMs; }
  // Power lost between closing this session and checkpointing the next: it's already logged.
  for (int i = 0; i < count; i++)
    if (entries[i].face == e.face && entries[i].boot == e.boot && entries[i].start == e.start &&
        entries[i].flags == e.flags) return false;
  e.seq = nextSeq++;
  append(e);
  Serial.printf("[log] recovered the session open at power-off: face %d, %lu s (until the last checkpoint)%s\n",
                e.face, (unsigned long)e.duration, e.flags & LOG_UNDATED ? ", undated" : "");
  return true;
}

void logBegin() {
  lock = xSemaphoreCreateRecursiveMutex();
  prefs.begin(NS, false);
  bootCount = prefs.getUInt(KEY_BOOT, 0) + 1;
  prefs.putUInt(KEY_BOOT, bootCount);
  nextSeq = prefs.getUInt(KEY_SEQ, 1);

  bool dirty = false;
  size_t len = prefs.getBytesLength(KEY_RING);
  if (len > 0 && len % sizeof(LogEntry) == 0 && len <= sizeof(entries)) {
    prefs.getBytes(KEY_RING, entries, len);
    count = len / sizeof(LogEntry);
  } else {
    count = 0;
    dirty = migrateV1();
  }
  // If power died between writing the ring and the seq, don't reuse a seq.
  if (count > 0 && entries[count - 1].seq >= nextSeq) nextSeq = entries[count - 1].seq + 1;
  if (nextSeq == 0) nextSeq = 1;
  if (recoverCheckpoint()) dirty = true;
  if (dirty) save();
  Serial.printf("[log] boot #%lu, %d stored session(s) (%d undated), next seq %lu\n", (unsigned long)bootCount,
                count, logUndatedCount(), (unsigned long)nextSeq);
}

bool logCloseSession(uint8_t face, int64_t startUs, int64_t endUs, LogEntry *out) {
  int64_t durUs = endUs - startUs;
  if (durUs < MIN_SESSION_US) return false;
  Guard g;

  LogEntry e = {};
  e.seq = nextSeq++;
  e.face = face;
  e.boot = (uint16_t)bootCount;
  e.duration = (uint32_t)(durUs / 1000000LL);
  int64_t startMs = startUs / 1000;
  if (synced) e.start = (uint32_t)((bootEpochMs + startMs) / 1000);
  else { e.start = (uint32_t)startMs; e.flags = LOG_UNDATED; }
  append(e);
  save();
  if (out) *out = e;
  return true;
}

void logCheckpoint(uint8_t face, int64_t startUs) {
  Guard g;
  ck.startMs = startUs / 1000;
  ck.aliveMs = uptimeMs();
  ck.bootEpochMs = synced ? bootEpochMs : 0;
  ck.boot = bootCount;
  ck.face = face;
  ckValid = true;
  prefs.putBytes(KEY_OPEN, &ck, sizeof ck);
}

// Early checkpoints (session age in ms) so any session that reaches the 10 s minimum
// survives a power cut; after the last one, every CHECKPOINT_MS.
static const int64_t EARLY_CK_MS[] = {MIN_SESSION_US / 1000, 30000, 60000};

void logCheckpointTick(uint8_t face, int64_t startUs) {
  const int64_t nowMs = uptimeMs(), startMs = startUs / 1000;
  {
    Guard g;
    if (ckValid && ck.face == face && ck.startMs == startMs) {
      bool due = nowMs - ck.aliveMs >= CHECKPOINT_MS;
      for (int64_t t : EARLY_CK_MS)
        if (nowMs - startMs >= t && ck.aliveMs - startMs < t) due = true;
      if (!due) return;
    }
  }
  logCheckpoint(face, startUs);
}

void logTimeSync(uint32_t epoch, const char *source) {
  Guard g;
  int64_t nowMs = uptimeMs();
  bootEpochMs = (int64_t)epoch * 1000 - nowMs;
  synced = true;
  const uint16_t cur = (uint16_t)bootCount;
  int exact = 0, approx = 0;

  // This boot: exact. The stored uptime is the low 32 bits; take the latest match <= now.
  uint32_t nowLo = (uint32_t)nowMs;
  for (int i = 0; i < count; i++) {
    LogEntry &e = entries[i];
    if (!(e.flags & LOG_UNDATED) || e.boot != cur) continue;
    int64_t up = nowMs - (int64_t)(uint32_t)(nowLo - e.start);
    e.start = (uint32_t)((bootEpochMs + up) / 1000);
    e.flags = 0;
    exact++;
  }

  // Earlier boots, newest first: the newest ends at this boot's start epoch, each older
  // boot ends where the next one starts. Spacing inside a boot is kept (uptime is exact).
  int64_t anchorMs = bootEpochMs;
  for (int i = count - 1; i >= 0; i--) {
    if (!(entries[i].flags & LOG_UNDATED)) continue;
    const uint16_t b = entries[i].boot;
    // Pass 1: span of this boot's entries (uptime unwrapped past 49.7 days, in seq order).
    int64_t wrap = 0, prev = -1, minStart = INT64_MAX, maxEnd = INT64_MIN;
    for (int j = 0; j < count; j++) {
      const LogEntry &e = entries[j];
      if (!(e.flags & LOG_UNDATED) || e.boot != b) continue;
      int64_t up = (int64_t)e.start + wrap;
      if (prev >= 0 && up < prev) { wrap += 1LL << 32; up += 1LL << 32; }
      prev = up;
      minStart = min(minStart, up);
      maxEnd = max(maxEnd, up + (int64_t)e.duration * 1000);
    }
    int64_t offsetMs = anchorMs - maxEnd;   // epoch ms of that boot's uptime 0 (estimated)
    // Pass 2: same walk, now writing the estimated epochs.
    wrap = 0; prev = -1;
    for (int j = 0; j < count; j++) {
      LogEntry &e = entries[j];
      if (!(e.flags & LOG_UNDATED) || e.boot != b) continue;
      int64_t up = (int64_t)e.start + wrap;
      if (prev >= 0 && up < prev) { wrap += 1LL << 32; up += 1LL << 32; }
      prev = up;
      e.start = (uint32_t)((offsetMs + up) / 1000);
      e.flags = LOG_APPROX;
      approx++;
    }
    anchorMs = offsetMs + minStart;
  }

  if (exact || approx) save();
  if (ckValid) {   // so a power loss now still yields a dated session
    ck.bootEpochMs = bootEpochMs;
    prefs.putBytes(KEY_OPEN, &ck, sizeof ck);
  }
  Serial.printf("[log] TIME_SYNC via %s: %lu (boot epoch %lld), dated %d exactly, %d approximately\n",
                source, (unsigned long)epoch, (long long)(bootEpochMs / 1000), exact, approx);
}

bool logTimeSynced() { return synced; }
uint32_t logBootEpoch() { Guard g; return synced ? (uint32_t)(bootEpochMs / 1000) : 0; }
uint32_t logBootCount() { return bootCount; }

uint32_t logAck(uint32_t seq) {
  Guard g;
  int n = 0;
  while (n < count && entries[n].seq <= seq && !(entries[n].flags & LOG_UNDATED)) n++;
  if (n == 0) return 0;
  memmove(&entries[0], &entries[n], (count - n) * sizeof(LogEntry));
  count -= n;
  save();
  return n;
}

int logCount() { Guard g; return count; }
uint32_t logNextSeq() { Guard g; return nextSeq; }

int logUndatedCount() {
  Guard g;
  int n = 0;
  for (int i = 0; i < count; i++) if (entries[i].flags & LOG_UNDATED) n++;
  return n;
}

int logCopyUploadable(LogEntry *out, int max) {
  Guard g;
  int n = 0;
  while (n < count && n < max && !(entries[n].flags & LOG_UNDATED)) { out[n] = entries[n]; n++; }
  return n;
}

bool logFindFrom(uint32_t minSeq, LogEntry &out, bool datedOnly) {
  Guard g;
  for (int i = 0; i < count; i++) {
    if (entries[i].seq < minSeq) continue;
    if (datedOnly && (entries[i].flags & LOG_UNDATED)) continue;
    out = entries[i];
    return true;
  }
  return false;
}

static void put32(uint8_t *p, uint32_t v) { p[0] = v; p[1] = v >> 8; p[2] = v >> 16; p[3] = v >> 24; }

void logEncode(const LogEntry &e, uint8_t out[13]) {
  put32(out + 0, e.seq);
  out[4] = e.face | ((e.flags & LOG_APPROX) ? 0x80 : 0);
  put32(out + 5, (e.flags & LOG_UNDATED) ? 0 : e.start);
  put32(out + 9, e.duration);
}
