// MPU-6050 access, gyro bias calibration and 6-axis Madgwick filter.
#pragma once
#include <Arduino.h>

struct ImuSample {   // in CUBE axes (IMU_MOUNT already applied)
  float ax, ay, az;   // g
  float gx, gy, gz;   // deg/s, bias NOT removed
};

bool imuBegin();                         // find + configure; false if not found
bool imuOk();
uint8_t imuAddress();
uint8_t imuWhoAmI();
bool mpuWrite(uint8_t reg, uint8_t val);
bool mpuRead(uint8_t reg, uint8_t *buf, uint8_t n);
bool imuRead(ImuSample &s);

// Feed every sample. Before the gyro is calibrated the quaternion is
// tilt-only from the accelerometer; afterwards it's the Madgwick output.
void imuUpdate(const ImuSample &s, uint32_t sampleMicros);
bool imuCalibrated();
void imuGyroBias(float out[3]);          // deg/s

// Quaternion w, x, y, z. Rotates vectors from the sensor frame into the
// world frame (Z up, away from gravity). Identity when flat with +Z up (yaw aside).
void imuQuat(float q[4]);

// Which face is up? 0-5 for +X,-X,+Y,-Y,+Z,-Z; -1 if mid-flip / tilted.
int faceUp(float ax, float ay, float az);
