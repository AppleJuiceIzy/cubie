// 0.96" SSD1306 128x64 OLED on face 5 (-Z): animated googly eyes.
// Shares the I2C bus with the MPU-6050. Wire isn't thread-safe, so every OLED
// call must come from the loop task (setup()/loop()), like all MPU-6050 access.
#pragma once
#include <Arduino.h>

bool oledBegin();     // call from setup() after imuBegin() (Wire is up). False if not found.
bool oledOk();

// A new face was accepted: happy eyes, a googly wobble, battery % in a corner for 3 s.
// face 5 (the screen pointing up): no happy eyes, it goes straight to the relaxed face.
void oledFlip(int face);

// Call every loop pass. face = accepted face (-1 none); moving = the cube is being
// handled. budgetUs = time we may spend on I2C before the next IMU read is due.
// Renders ~16 fps and sends only changed 32-byte chunks, so a frame is spread over
// several IMU periods instead of blocking for ~25 ms.
void oledTick(uint32_t nowMs, int face, bool moving, int32_t budgetUs);

void oledPrintStatus();
