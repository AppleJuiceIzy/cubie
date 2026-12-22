// LEDs, vibration motor and battery.
#pragma once
#include <Arduino.h>
#include <Adafruit_NeoPixel.h>

extern Adafruit_NeoPixel strip;

void hwBegin();

// LEDs
void fillAll(uint32_t c);
uint32_t scale(uint32_t c, float k);
// Vivid LED version of a face colour: keep the hue, full saturation and value, then
// gamma-correct. Near-whites (saturation < 25%) stay white instead of turning a hue.
uint32_t ledColor(uint32_t rgb);
void showFace(int f, bool pop);   // pop = full colour, else 60%
void ledChainTest();
void setLedBrightness(uint8_t b);

// Red low-battery warning: 3 blinks, 250 ms on / 250 ms off (non-blocking).
// While it plays, showFace() does nothing. warnUpdate() returns true once when
// the blink finishes, so the caller can restore the face colour.
void warnStart();
void warnCancel();
bool warnActive();
bool warnUpdate();

// Serial P: each face colour for 1.5 s in turn (non-blocking). showFace() does nothing
// while it runs; previewUpdate() returns true once when it ends.
void previewStart();
bool previewActive();
bool previewUpdate();

// Sync / setup-portal status on all LEDs (non-blocking). A flash shows over the pulse;
// when the flash ends the pulse (if still set) carries on. showFace() does nothing while
// either is active. statusUpdate() returns true once when both have ended, so the caller
// can restore the face colour. The red battery warning and the P preview take priority.
void statusPulse(uint32_t rgb);              // slow ~2 s pulse in this colour; 0 = stop
void statusFlash(uint32_t rgb, uint16_t ms); // solid colour for ms
bool statusActive();
bool statusUpdate();

// Vibration (non-blocking; call vibUpdate() every loop)
void buzz(int ms);
void buzzDouble();                 // two short buzzes (BLE connect, sync OK)
void buzzTriple();                 // three short buzzes (sync: bad cube key)
void vibUpdate();

// Battery
float batteryVolts();              // NAN if no divider
int batteryPercent(float v);       // -1 if unknown
