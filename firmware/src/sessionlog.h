// Session log: NVS-backed ring buffer of finished face sessions (PROTOCOL.md "Log entry").
//
// Dating: a session closed before the clock is known is stored UNDATED, as
// (boot counter, uptime ms of that boot). On the next TIME_SYNC (BLE or NTP):
//   - entries from this boot get exact epochs (boot epoch + uptime);
//   - entries from earlier boots are placed so the newest earlier boot ends at this
//     boot's start epoch, older boots back-to-back before it, keeping the spacing
//     inside each boot, and flagged APPROX.
// Undated entries are never uploaded, DUMPed, sent live or deleted by an ACK.
//
// Power loss mid-session: the open session is checkpointed to NVS (at every flip, at
// 10/30/60 s, then every CHECKPOINT_MS); the next boot closes it at the last checkpoint.
#pragma once
#include <Arduino.h>

#define LOG_UNDATED 0x01   // start = uptime ms of boot `boot`, waiting for a clock sync
#define LOG_APPROX  0x02   // start was estimated (an earlier boot that never synced)

struct LogEntry {        // stored in NVS exactly like this (16 bytes)
  uint32_t seq;
  uint32_t start;        // unix epoch s; while LOG_UNDATED: uptime ms (low 32 bits) of boot `boot`
  uint32_t duration;     // s
  uint16_t boot;         // boot counter (low 16 bits) of the boot the session started in
  uint8_t  face;         // 0-5
  uint8_t  flags;        // LOG_UNDATED | LOG_APPROX
};
static_assert(sizeof(LogEntry) == 16, "LogEntry layout changed: bump the NVS key");

void logBegin();         // loads the log, bumps the boot counter, recovers a checkpointed session

// Close a session. Returns true (and fills *out) if it was logged (>= 10 s).
bool logCloseSession(uint8_t face, int64_t startUs, int64_t endUs, LogEntry *out);

// Save the open session (face, start, alive = now) so a power loss doesn't lose it.
// Call when a face is accepted (and before a deliberate reboot).
void logCheckpoint(uint8_t face, int64_t startUs);
// Call every loop pass while a face is up. Checkpoints at session age 10 s, 30 s and
// 60 s, then every CHECKPOINT_MS: a session >= 10 s always survives a power cut.
void logCheckpointTick(uint8_t face, int64_t startUs);

// TIME_SYNC (BLE 0x01 or NTP): boot epoch = epoch - uptime. Dates every undated entry.
void logTimeSync(uint32_t epoch, const char *source);
bool logTimeSynced();
uint32_t logBootEpoch();
uint32_t logBootCount();

// All functions are thread-safe (the Wi-Fi task uploads and acks too).
uint32_t logAck(uint32_t seq);           // delete dated entries with seq <= seq; returns how many
int logCount();
int logUndatedCount();                   // entries waiting for a clock sync
// First entry with seq >= minSeq (copy). datedOnly: skip undated entries (DUMP).
bool logFindFrom(uint32_t minSeq, LogEntry &out, bool datedOnly = false);
// Copy up to `max` oldest entries for Wi-Fi upload, stopping at the first undated one.
int logCopyUploadable(LogEntry *out, int max);
uint32_t logNextSeq();

// 13-byte wire format from PROTOCOL.md: face byte bit 7 = approximate start.
// Only call for dated entries.
void logEncode(const LogEntry &e, uint8_t out[13]);
