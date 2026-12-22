#include "facecolors.h"
#include "config.h"
#include <Preferences.h>

static const uint32_t DEFAULT_COLORS[FACES] = {
  0x2D6BFF,  // 0 +X  study  - blue
  0xFF3B30,  // 1 -X  gym    - red
  0xA855F7,  // 2 +Y  edit   - purple
  0x34D399,  // 3 -Y  break  - green
  0xF4C03C,  // 4 +Z  social - gold
  0xFFF6E0,  // 5 -Z  the googly-eyes face - warm white (fixed)
};

uint32_t FACE_COLORS[FACES];

static const char *NS = "cubefaces";
static const char *KEY = "rgb";   // 15 bytes: r,g,b for faces 0-4

static portMUX_TYPE mux = portMUX_INITIALIZER_UNLOCKED;
static uint32_t offered[CUSTOM_FACES];
static volatile bool offerPending = false;

static void save() {
  uint8_t b[CUSTOM_FACES * 3];
  for (int i = 0; i < CUSTOM_FACES; i++) {
    b[i * 3] = FACE_COLORS[i] >> 16; b[i * 3 + 1] = FACE_COLORS[i] >> 8; b[i * 3 + 2] = FACE_COLORS[i];
  }
  Preferences p;
  p.begin(NS, false);
  p.putBytes(KEY, b, sizeof(b));
  p.end();
}

void faceColorsBegin() {
  memcpy(FACE_COLORS, DEFAULT_COLORS, sizeof(FACE_COLORS));
  Preferences p;
  p.begin(NS, true);
  uint8_t b[CUSTOM_FACES * 3];
  bool ok = p.getBytesLength(KEY) == sizeof(b) && p.getBytes(KEY, b, sizeof(b)) == sizeof(b);
  p.end();
  if (ok)
    for (int i = 0; i < CUSTOM_FACES; i++)
      FACE_COLORS[i] = (uint32_t)b[i * 3] << 16 | (uint32_t)b[i * 3 + 1] << 8 | b[i * 3 + 2];
  Serial.printf("[faces] colours %s\n", ok ? "loaded from NVS" : "at defaults");
}

bool setFaceColor(int face, uint32_t rgb) {
  if (face < 0 || face >= CUSTOM_FACES) return false;
  rgb &= 0xFFFFFF;
  if (FACE_COLORS[face] == rgb) return false;
  FACE_COLORS[face] = rgb;
  save();
  return true;
}

void faceColorsOffer(const uint32_t rgb[CUSTOM_FACES]) {
  portENTER_CRITICAL(&mux);
  memcpy(offered, rgb, sizeof(offered));
  offerPending = true;
  portEXIT_CRITICAL(&mux);
}

uint8_t faceColorsPoll() {
  if (!offerPending) return 0;
  uint32_t c[CUSTOM_FACES];
  portENTER_CRITICAL(&mux);
  memcpy(c, offered, sizeof(c));
  offerPending = false;
  portEXIT_CRITICAL(&mux);

  uint8_t changed = 0;
  for (int i = 0; i < CUSTOM_FACES; i++)
    if (FACE_COLORS[i] != c[i]) { FACE_COLORS[i] = c[i]; changed |= 1 << i; }
  if (changed) save();   // one NVS write for the whole set
  return changed;
}

static int hexVal(char ch) {
  if (ch >= '0' && ch <= '9') return ch - '0';
  if (ch >= 'a' && ch <= 'f') return ch - 'a' + 10;
  if (ch >= 'A' && ch <= 'F') return ch - 'A' + 10;
  return -1;
}

bool parseFaceColors(const String &json, uint32_t out[CUSTOM_FACES]) {
  int k = json.indexOf("\"faces\"");
  if (k < 0) return false;
  const char *p = json.c_str() + k + 7;
  while (*p == ' ' || *p == ':' || *p == '\t' || *p == '\n' || *p == '\r') p++;
  if (*p++ != '[') return false;
  for (int i = 0; i < CUSTOM_FACES; i++) {
    while (*p == ' ' || *p == ',' || *p == '\t' || *p == '\n' || *p == '\r') p++;
    if (p[0] != '"' || p[1] != '#') return false;
    uint32_t v = 0;
    for (int j = 0; j < 6; j++) {
      int h = hexVal(p[2 + j]);
      if (h < 0) return false;
      v = v << 4 | h;
    }
    if (p[8] != '"') return false;
    out[i] = v;
    p += 9;
  }
  while (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r') p++;
  return *p == ']';   // exactly 5
}

void printFaceColors() {
  Serial.println("[faces] LED colours:");
  for (int i = 0; i < FACES; i++)
    Serial.printf("  face %d (%s): #%06lX%s\n", i, FACE_NAMES[i], (unsigned long)FACE_COLORS[i],
                  i >= CUSTOM_FACES ? "  (fixed, the googly-eyes face)"
                  : FACE_COLORS[i] == DEFAULT_COLORS[i] ? "  (default)" : "  (custom)");
}
