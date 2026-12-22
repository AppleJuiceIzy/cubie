// Custom LED colours for faces 0-4 (PROTOCOL.md v1.3), stored in NVS.
// Face 5 is always warm white. FACE_COLORS[] (config.h) holds the live values.
#pragma once
#include <Arduino.h>

#define CUSTOM_FACES 5

void faceColorsBegin();                       // load from NVS (defaults if nothing saved)

// loop() only: set one face, save to NVS. Returns true if the colour changed.
bool setFaceColor(int face, uint32_t rgb);

// Any task (the Wi-Fi task): hand over colours for faces 0-4 from /cube-battery.
void faceColorsOffer(const uint32_t rgb[CUSTOM_FACES]);
// loop() only: apply an offered set if it differs from what's stored. Returns a
// bitmask of the faces that changed (0 = nothing to do).
uint8_t faceColorsPoll();

// Parse `"faces": ["#RRGGBB" x5]` out of a JSON response. False if absent or malformed.
bool parseFaceColors(const String &json, uint32_t out[CUSTOM_FACES]);

void printFaceColors();
