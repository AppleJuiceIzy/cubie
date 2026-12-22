#include "imu.h"
#include "config.h"
#include <Wire.h>

// ---------------- REGISTER ACCESS ----------------
static uint8_t mpuAddr = 0x68;
static bool mpuOk = false;

bool mpuWrite(uint8_t reg, uint8_t val) {
  Wire.beginTransmission(mpuAddr);
  Wire.write(reg);
  Wire.write(val);
  return Wire.endTransmission() == 0;
}

bool mpuRead(uint8_t reg, uint8_t *buf, uint8_t n) {
  Wire.beginTransmission(mpuAddr);
  Wire.write(reg);
  if (Wire.endTransmission(false) != 0) return false;
  if (Wire.requestFrom((int)mpuAddr, (int)n) != n) return false;
  for (uint8_t i = 0; i < n; i++) buf[i] = Wire.read();
  return true;
}

static bool findMpu() {
  const uint8_t addrs[] = {0x68, 0x69};
  for (uint8_t a : addrs) {
    Wire.beginTransmission(a);
    if (Wire.endTransmission() == 0) { mpuAddr = a; return true; }
  }
  return false;
}

static const float ACCEL_LSB_PER_G   = 8192.0f;  // +/-4 g
static const float GYRO_LSB_PER_DPS  = 16.4f;    // +/-2000 dps

bool imuBegin() {
  Wire.begin(PIN_SDA, PIN_SCL, 400000);
  mpuOk = findMpu();
  if (!mpuOk) return false;
  mpuWrite(0x6B, 0x01);   // wake up, clock = PLL on X gyro (more stable than internal osc)
  delay(50);
  mpuWrite(0x1A, 0x03);   // digital low-pass filter ~44 Hz (gyro output rate 1 kHz)
  mpuWrite(0x19, 0x04);   // sample rate = 1 kHz / (1 + 4) = 200 Hz
  mpuWrite(0x1B, 0x18);   // gyro range +/-2000 dps (16.4 LSB/dps)
  mpuWrite(0x1C, 0x08);   // accel range +/-4 g (8192 LSB/g)
  return true;
}

bool imuOk() { return mpuOk; }
uint8_t imuAddress() { return mpuAddr; }
uint8_t imuWhoAmI() { uint8_t who = 0; mpuRead(0x75, &who, 1); return who; }

// ---------------- MOUNTING ROTATION ----------------
static constexpr int8_t MOUNT[3][3] = IMU_MOUNT;
static constexpr int mountDot(int i, int j) {   // row i . row j
  return MOUNT[i][0] * MOUNT[j][0] + MOUNT[i][1] * MOUNT[j][1] + MOUNT[i][2] * MOUNT[j][2];
}
static constexpr int mountDet() {
  return MOUNT[0][0] * (MOUNT[1][1] * MOUNT[2][2] - MOUNT[1][2] * MOUNT[2][1])
       - MOUNT[0][1] * (MOUNT[1][0] * MOUNT[2][2] - MOUNT[1][2] * MOUNT[2][0])
       + MOUNT[0][2] * (MOUNT[1][0] * MOUNT[2][1] - MOUNT[1][1] * MOUNT[2][0]);
}
static_assert(mountDot(0, 0) == 1 && mountDot(1, 1) == 1 && mountDot(2, 2) == 1 &&
              mountDot(0, 1) == 0 && mountDot(0, 2) == 0 && mountDot(1, 2) == 0,
              "IMU_MOUNT must be orthonormal (a pure rotation)");
static_assert(mountDet() == 1, "IMU_MOUNT must have determinant +1 (right-handed, no mirroring)");

static void mountRotate(float &x, float &y, float &z) {
  const float v[3] = {x, y, z};
  x = MOUNT[0][0] * v[0] + MOUNT[0][1] * v[1] + MOUNT[0][2] * v[2];
  y = MOUNT[1][0] * v[0] + MOUNT[1][1] * v[1] + MOUNT[1][2] * v[2];
  z = MOUNT[2][0] * v[0] + MOUNT[2][1] * v[1] + MOUNT[2][2] * v[2];
}

bool imuRead(ImuSample &s) {
  uint8_t b[14];   // accel (6), temperature (2), gyro (6)
  if (!mpuRead(0x3B, b, 14)) return false;
  s.ax = (int16_t)(b[0] << 8 | b[1]) / ACCEL_LSB_PER_G;
  s.ay = (int16_t)(b[2] << 8 | b[3]) / ACCEL_LSB_PER_G;
  s.az = (int16_t)(b[4] << 8 | b[5]) / ACCEL_LSB_PER_G;
  s.gx = (int16_t)(b[8] << 8 | b[9]) / GYRO_LSB_PER_DPS;
  s.gy = (int16_t)(b[10] << 8 | b[11]) / GYRO_LSB_PER_DPS;
  s.gz = (int16_t)(b[12] << 8 | b[13]) / GYRO_LSB_PER_DPS;
  // raw sensor axes -> cube axes (same rotation for both, so the gyro matches the accel)
  mountRotate(s.ax, s.ay, s.az);
  mountRotate(s.gx, s.gy, s.gz);
  return true;
}

int faceUp(float ax, float ay, float az) {
  float v[3] = {ax, ay, az};
  int best = 0;
  for (int i = 1; i < 3; i++) if (fabsf(v[i]) > fabsf(v[best])) best = i;
  if (fabsf(v[best]) < 0.75f) return -1;          // not resting flat
  return best * 2 + (v[best] > 0 ? 0 : 1);
}

// ---------------- QUATERNION STATE ----------------
// q = (w, x, y, z), sensor -> world. Madgwick's IMU update converges so that
// R(q)^T * [0,0,1] = normalised accel, i.e. world Z is "up" (away from gravity).
static float q0 = 1, q1 = 0, q2 = 0, q3 = 0;
static uint32_t lastMicros = 0;
static bool haveLast = false;

void imuQuat(float q[4]) { q[0] = q0; q[1] = q1; q[2] = q2; q[3] = q3; }

// Tilt-only quaternion from the accelerometer (yaw = 0): the shortest rotation
// taking the measured "up" vector in sensor coords onto world +Z.
static void quatFromAccel(float ax, float ay, float az) {
  float n = sqrtf(ax * ax + ay * ay + az * az);
  if (n < 1e-6f) return;
  ax /= n; ay /= n; az /= n;
  float w = 1.0f + az, x = ay, y = -ax, z = 0.0f;   // [1 + u.v, u x v] with v = +Z
  if (w < 1e-6f) { w = 0; x = 1; y = 0; }           // upside down: 180 deg about X
  float r = 1.0f / sqrtf(w * w + x * x + y * y + z * z);
  q0 = w * r; q1 = x * r; q2 = y * r; q3 = z * r;
}

// 6-axis Madgwick (gyro in rad/s, accel any units).
static void madgwickUpdate(float gx, float gy, float gz, float ax, float ay, float az, float dt) {
  float qDot1 = 0.5f * (-q1 * gx - q2 * gy - q3 * gz);
  float qDot2 = 0.5f * ( q0 * gx + q2 * gz - q3 * gy);
  float qDot3 = 0.5f * ( q0 * gy - q1 * gz + q3 * gx);
  float qDot4 = 0.5f * ( q0 * gz + q1 * gy - q2 * gx);

  float an = sqrtf(ax * ax + ay * ay + az * az);
  if (an > 1e-6f) {
    ax /= an; ay /= an; az /= an;
    float _2q0 = 2 * q0, _2q1 = 2 * q1, _2q2 = 2 * q2, _2q3 = 2 * q3;
    float _4q0 = 4 * q0, _4q1 = 4 * q1, _4q2 = 4 * q2;
    float _8q1 = 8 * q1, _8q2 = 8 * q2;
    float q0q0 = q0 * q0, q1q1 = q1 * q1, q2q2 = q2 * q2, q3q3 = q3 * q3;

    // Gradient-descent corrective step
    float s0 = _4q0 * q2q2 + _2q2 * ax + _4q0 * q1q1 - _2q1 * ay;
    float s1 = _4q1 * q3q3 - _2q3 * ax + 4.0f * q0q0 * q1 - _2q0 * ay - _4q1 + _8q1 * q1q1 + _8q1 * q2q2 + _4q1 * az;
    float s2 = 4.0f * q0q0 * q2 + _2q0 * ax + _4q2 * q3q3 - _2q3 * ay - _4q2 + _8q2 * q1q1 + _8q2 * q2q2 + _4q2 * az;
    float s3 = 4.0f * q1q1 * q3 - _2q1 * ax + 4.0f * q2q2 * q3 - _2q2 * ay;
    float sn = sqrtf(s0 * s0 + s1 * s1 + s2 * s2 + s3 * s3);
    if (sn > 1e-9f) {
      qDot1 -= MADGWICK_BETA * s0 / sn;
      qDot2 -= MADGWICK_BETA * s1 / sn;
      qDot3 -= MADGWICK_BETA * s2 / sn;
      qDot4 -= MADGWICK_BETA * s3 / sn;
    }
  }

  q0 += qDot1 * dt; q1 += qDot2 * dt; q2 += qDot3 * dt; q3 += qDot4 * dt;
  float r = 1.0f / sqrtf(q0 * q0 + q1 * q1 + q2 * q2 + q3 * q3);
  q0 *= r; q1 *= r; q2 *= r; q3 *= r;
}

// ---------------- GYRO BIAS CALIBRATION ----------------
// Collect 1 s windows; accept the mean as bias only if the cube was still
// (low gyro and accel spread). Otherwise start a new window.
static const int   CAL_SAMPLES       = 200;     // 1 s at 200 Hz
static const float CAL_MAX_GYRO_STD  = 1.0f;    // deg/s
static const float CAL_MAX_ACCEL_STD = 0.02f;   // g
static bool calibrated = false;
static float bias[3] = {0, 0, 0};
static int calN = 0;
static double calSum[3], calSq[3], calASum, calASq;
static uint32_t calLastMsg = 0;

bool imuCalibrated() { return calibrated; }
void imuGyroBias(float out[3]) { out[0] = bias[0]; out[1] = bias[1]; out[2] = bias[2]; }

static void calibrationFeed(const ImuSample &s) {
  if (calN == 0) {
    for (int i = 0; i < 3; i++) calSum[i] = calSq[i] = 0;
    calASum = calASq = 0;
  }
  const float g[3] = {s.gx, s.gy, s.gz};
  for (int i = 0; i < 3; i++) { calSum[i] += g[i]; calSq[i] += (double)g[i] * g[i]; }
  float am = sqrtf(s.ax * s.ax + s.ay * s.ay + s.az * s.az);
  calASum += am; calASq += (double)am * am;
  if (++calN < CAL_SAMPLES) return;

  float gstd = 0;
  for (int i = 0; i < 3; i++) {
    double m = calSum[i] / calN;
    gstd = fmaxf(gstd, sqrtf(fmax(0.0, calSq[i] / calN - m * m)));
  }
  double am_ = calASum / calN;
  float astd = sqrtf(fmax(0.0, calASq / calN - am_ * am_));
  calN = 0;

  if (gstd < CAL_MAX_GYRO_STD && astd < CAL_MAX_ACCEL_STD) {
    for (int i = 0; i < 3; i++) bias[i] = calSum[i] / CAL_SAMPLES;
    calibrated = true;
    Serial.printf("[imu] gyro calibrated: bias %+.2f %+.2f %+.2f dps (noise %.2f dps)\n",
                  bias[0], bias[1], bias[2], gstd);
  } else if (millis() - calLastMsg > 3000) {
    calLastMsg = millis();
    Serial.printf("[imu] cube moved during gyro calibration (gyro std %.2f dps, accel std %.3f g), retrying. Keep it still.\n",
                  gstd, astd);
  }
}

void imuUpdate(const ImuSample &s, uint32_t sampleMicros) {
  float dt = haveLast ? (sampleMicros - lastMicros) * 1e-6f : 0.0f;
  lastMicros = sampleMicros; haveLast = true;
  if (dt > 0.1f) dt = 0.1f;   // after a long blocking call (e.g. 'l' test), don't over-integrate

  if (!calibrated) {
    calibrationFeed(s);
    quatFromAccel(s.ax, s.ay, s.az);   // tilt-only until the gyro is trusted; seeds the filter
    return;
  }
  const float d2r = DEG_TO_RAD;
  madgwickUpdate((s.gx - bias[0]) * d2r, (s.gy - bias[1]) * d2r, (s.gz - bias[2]) * d2r,
                 s.ax, s.ay, s.az, dt);
}
