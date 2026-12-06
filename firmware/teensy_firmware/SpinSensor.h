/*
 * GY-521 (MPU-6050) spin-rate reader for the Teensy 4.1 sketch.
 *
 * Included by teensy_firmware.ino. The chip shares I2C0 with the INA219
 * (BatteryMonitor.h): SDA pin 18, SCL pin 19. This header never calls
 * Wire.end() and it uses the same 400 kHz clock. poll() does at most one
 * I2C transaction per call, and the sketch skips that call while the
 * INA219 is between its own two register reads.
 *
 * Mounting assumption (GYRO_SPIN_AXIS):
 *   The LED strip is a radius. It sweeps a plane as the poi turns, and the
 *   angular-velocity vector is perpendicular to that plane (the handle
 *   axle). The default axis is Z, the MPU-6050 axis that sticks out of the
 *   GY-521 PCB. That matches a board mounted flat, parallel to the sweep
 *   plane, so Z lies along the axle. X is 0 and Y is 1 if a later PCB
 *   stands the chip on edge. Change GYRO_SPIN_AXIS and reflash. The web
 *   UI shows the axis and does not write it: the orientation is a board
 *   constant, same as the shunt value on the INA219.
 *
 * Column time, when speed sync is on and the rate is at least the minimum:
 *   column_seconds = degreesPerColumn / abs(degPerSec)
 *   The image is not stretched to 360 degrees. currentColumn already
 *   wraps at the bitmap width, so the picture tiles around the circle
 *   at a constant angular width per column. A leash poi (swung on a
 *   tether) needs that: one image per revolution squashes the art.
 *   Auto pitch sets degreesPerColumn so the arc of one column at the
 *   spin radius equals the LED pitch (60 LEDs/m, 16.67 mm). At 60 cm
 *   that is 1.59 degrees. A manual degreesPerColumn overrides it.
 *   Below the minimum rate, or with no chip, columnPeriodUs() returns 0
 *   and the sketch keeps the existing frameDelay millisecond gate.
 *
 * Full scale is ±2000 deg/s (about 333 RPM, 5.56 rev/s). A faster spin
 * saturates the register. Direction does not reverse the column order;
 * timing uses the absolute rate.
 *
 * Power the module from 3.3 V. AD0 tied low selects address 0x68.
 * WHO_AM_I (0x75) must read 0x68. A clone that answers 0x70 is ignored
 * and column timing stays on frameDelay.
 */

#ifndef SPIN_SENSOR_H
#define SPIN_SENSOR_H

#if defined(__INTELLISENSE__) || defined(__clangd__)
  #include <cstdint>

  struct SpinSensorSerialShim {
    template <typename T>
    void println(const T&) {}
    void print(const char*) {}
  };

  struct SpinSensorWireShim {
    void begin() {}
    void setClock(uint32_t) {}
    void setSDA(uint8_t) {}
    void setSCL(uint8_t) {}
    void beginTransmission(uint8_t) {}
    uint8_t endTransmission() { return 0; }
    uint8_t endTransmission(bool) { return 0; }
    void write(uint8_t) {}
    uint8_t requestFrom(uint8_t, uint8_t) { return 0; }
    int available() { return 0; }
    int read() { return 0; }
  };

  static SpinSensorSerialShim Serial;
  static SpinSensorWireShim Wire;

  inline unsigned long millis() { return 0; }
#elif __has_include(<Arduino.h>)
  #include <Arduino.h>
  #include <Wire.h>
#elif __has_include(<WProgram.h>)
  #include <WProgram.h>
  #include <Wire.h>
#else
  #error "Wire.h not found. Build this header with the Teensy 4.1 core."
#endif

#ifndef GYRO_I2C_SDA_PIN
#define GYRO_I2C_SDA_PIN 18
#endif
#ifndef GYRO_I2C_SCL_PIN
#define GYRO_I2C_SCL_PIN 19
#endif

// AD0 low. AD0 high would be 0x69. Do not change this without the strap.
static const uint8_t GYRO_I2C_ADDRESS = 0x68;
static const uint32_t GYRO_I2C_CLOCK_HZ = 400000;

static const uint8_t MPU6050_REG_SMPLRT_DIV = 0x19;
static const uint8_t MPU6050_REG_CONFIG = 0x1A;
static const uint8_t MPU6050_REG_GYRO_CONFIG = 0x1B;
static const uint8_t MPU6050_REG_PWR_MGMT_1 = 0x6B;
static const uint8_t MPU6050_REG_WHO_AM_I = 0x75;
static const uint8_t MPU6050_REG_GYRO_XOUT_H = 0x43;
static const uint8_t MPU6050_WHO_AM_I_VALUE = 0x68;

// CLKSEL = 1: PLL with the X gyro, sleep cleared.
static const uint8_t MPU6050_PWR_WAKE = 0x01;

// CONFIG bits 2:0. 3 = gyro bandwidth 42 Hz, 4.8 ms delay, 1 kHz rate.
static const uint8_t GYRO_DLPF_CFG = 3;

// GYRO_CONFIG bits 4:3. 3 = ±2000 deg/s. Sensitivity 16.4 LSB per deg/s.
static const uint8_t GYRO_FS_SEL = 3;
static const uint8_t GYRO_CONFIG_VALUE = (uint8_t)(GYRO_FS_SEL << 3);
static const float GYRO_LSB_PER_DPS = 16.4f;
static const int16_t GYRO_FULL_SCALE_DPS = 2000;

// Sample rate = 1 kHz / (1 + SMPLRT_DIV) while the DLPF is on. 100 Hz.
static const uint8_t GYRO_SMPLRT_DIV = 9;

// One-pole smoother on each new sample. 0.2 at 100 Hz is about a 40 ms
// time constant: fast enough to follow a spin-up, slow enough to ignore
// a single noisy sample.
static const float GYRO_SMOOTH_ALPHA = 0.2f;

// 0 = X, 1 = Y, 2 = Z. Default Z is perpendicular to the PCB, which is
// the spin axis when the board is parallel to the LED sweep plane.
static const uint8_t GYRO_SPIN_AXIS = 2;
static_assert(GYRO_SPIN_AXIS <= 2, "GYRO_SPIN_AXIS is 0=X, 1=Y, or 2=Z");

static const uint32_t GYRO_SAMPLE_PERIOD_MS = 10;
static const uint32_t GYRO_RETRY_PERIOD_MS = 5000;
static const uint32_t GYRO_WAKE_SETTLE_MS = 100;
static const uint32_t GYRO_STALE_MS = 250;

// 60 LEDs/m. Center-to-center pitch is 16.666... mm. Auto column pitch
// makes one column's arc at the spin radius equal this length.
static const float GYRO_LED_PITCH_MM = 1000.0f / 60.0f;

// Runtime defaults. EEPROM (sketch, address 32, magic 0xC6) overrides these.
// A leash plus handle is about 60 cm from the spin center to the middle
// of the strip. Auto is on, so the column pitch is computed from that.
static const bool GYRO_SYNC_ENABLED_DEFAULT = true;
static const bool GYRO_AUTO_PITCH_DEFAULT = true;
static const uint8_t GYRO_RADIUS_CM_DEFAULT = 60;
static const uint8_t GYRO_RADIUS_CM_MIN = 10;
static const uint8_t GYRO_RADIUS_CM_MAX = 150;
static const uint16_t GYRO_MIN_RATE_DPS_DEFAULT = 180;

// Column pitch is stored in centidegrees (0.01 deg). 20 = 0.20 deg, 1000 = 10.00 deg.
static const uint16_t GYRO_COLUMN_CENTIDEG_MIN = 20;
static const uint16_t GYRO_COLUMN_CENTIDEG_MAX = 1000;
static const uint16_t GYRO_MIN_RATE_MIN = 30;
static const uint16_t GYRO_MIN_RATE_MAX = 1500;

// degrees = (pitch_mm / radius_mm) * (180 / pi). Centidegrees, rounded.
inline uint16_t gyroColumnCentidegForRadius(uint8_t radiusCm) {
  const float radiusMm = (float)radiusCm * 10.0f;
  const float degrees = (GYRO_LED_PITCH_MM / radiusMm) * (180.0f / 3.14159265f);
  float centi = degrees * 100.0f + 0.5f;
  if (centi < (float)GYRO_COLUMN_CENTIDEG_MIN) centi = (float)GYRO_COLUMN_CENTIDEG_MIN;
  if (centi > (float)GYRO_COLUMN_CENTIDEG_MAX) centi = (float)GYRO_COLUMN_CENTIDEG_MAX;
  return (uint16_t)centi;
}

// APA102 clock-out for 32 LEDs needs a few hundred microseconds.
// 500 µs is the fastest column. 50 ms is the slowest while tracking,
// so a narrow image near the minimum rate cannot freeze the strip.
static const uint32_t GYRO_COLUMN_MIN_US = 500;
static const uint32_t GYRO_COLUMN_MAX_US = 50000;

class SpinSensor {
public:
  // Starts Wire at GYRO_I2C_CLOCK_HZ and probes WHO_AM_I. True when the
  // chip answered 0x68. Samples start after the wake settle, from poll().
  bool begin();
  // busHeld: the INA219 still has a second register to read. Skip I2C.
  void poll(uint32_t nowMs, bool busHeld);

  bool isPresent() const { return m_identified && m_phase == PhaseReady; }
  bool hasFreshSample() const;
  bool syncEnabled() const { return m_syncEnabled; }
  bool autoPitch() const { return m_autoPitch; }
  uint8_t radiusCm() const { return m_radiusCm; }
  // Manual override, in centidegrees. Timing uses effectiveColumnCentideg().
  uint16_t columnCentideg() const { return m_columnCentideg; }
  uint16_t effectiveColumnCentideg() const;
  uint16_t minRateDegPerSec() const { return m_minRateDps; }
  uint8_t axis() const { return GYRO_SPIN_AXIS; }
  static const char* axisName();

  // Signed, smoothed, degrees per second. 0 until the first sample.
  float rateDegPerSec() const { return m_haveSample ? m_smoothedDps : 0.0f; }
  float rpm() const { return rateDegPerSec() / 6.0f; }
  float revPerSec() const { return rateDegPerSec() / 360.0f; }

  // True only while column timing should follow the gyro.
  bool tracking() const;

  // Rejects out-of-range values and leaves the previous settings in place.
  // Radius 10..150 cm. Column pitch 0.20..10.00 deg. Minimum rate 30..1500 deg/s.
  bool setConfig(bool enabled, bool autoPitch, uint8_t radiusCm, uint16_t columnCentideg, uint16_t minRateDps);

  // Microseconds per image column. 0 means "use frameDelay exactly".
  // Does not depend on image width: the bitmap tiles by wrapping columns.
  uint32_t columnPeriodUs() const;

private:
  enum Phase : uint8_t {
    PhaseAbsent,
    PhaseWriteWake,
    PhaseWake,
    PhaseWriteDlpf,
    PhaseWriteFs,
    PhaseWriteDiv,
    PhaseReady
  };

  bool readRegister(uint8_t reg, uint8_t& value);
  bool writeRegister(uint8_t reg, uint8_t value);
  bool readAxis(int16_t& raw);
  bool probeWhoAmI();
  void loseChip(uint32_t nowMs);
  void acceptSample(int16_t raw, uint32_t nowMs);
  static bool configAccepted(uint8_t radiusCm, uint16_t columnCentideg, uint16_t minRateDps);
  static float absoluteRate(float rate);

  Phase m_phase = PhaseAbsent;
  bool m_wireReady = false;
  bool m_identified = false;
  bool m_haveSample = false;
  bool m_syncEnabled = GYRO_SYNC_ENABLED_DEFAULT;
  bool m_autoPitch = GYRO_AUTO_PITCH_DEFAULT;
  uint8_t m_radiusCm = GYRO_RADIUS_CM_DEFAULT;
  // 159 centidegrees is the auto pitch at 60 cm (1.59 deg). Kept equal
  // so turning auto off starts from the same column angle.
  uint16_t m_columnCentideg = 159;
  uint16_t m_minRateDps = GYRO_MIN_RATE_DPS_DEFAULT;
  uint32_t m_wakeMs = 0;
  uint32_t m_lastSampleMs = 0;
  uint32_t m_lastAttemptMs = 0;
  float m_smoothedDps = 0.0f;
};

inline const char* SpinSensor::axisName() {
  if (GYRO_SPIN_AXIS == 0) return "X";
  if (GYRO_SPIN_AXIS == 1) return "Y";
  return "Z";
}

inline bool SpinSensor::configAccepted(uint8_t radiusCm, uint16_t columnCentideg, uint16_t minRateDps) {
  if (radiusCm < GYRO_RADIUS_CM_MIN || radiusCm > GYRO_RADIUS_CM_MAX) return false;
  if (columnCentideg < GYRO_COLUMN_CENTIDEG_MIN || columnCentideg > GYRO_COLUMN_CENTIDEG_MAX) return false;
  if (minRateDps < GYRO_MIN_RATE_MIN || minRateDps > GYRO_MIN_RATE_MAX) return false;
  return true;
}

inline uint16_t SpinSensor::effectiveColumnCentideg() const {
  if (m_autoPitch) return gyroColumnCentidegForRadius(m_radiusCm);
  return m_columnCentideg;
}

inline float SpinSensor::absoluteRate(float rate) {
  return (rate < 0.0f) ? -rate : rate;
}

inline bool SpinSensor::hasFreshSample() const {
  if (!isPresent() || !m_haveSample) return false;
  return (millis() - m_lastSampleMs) <= GYRO_STALE_MS;
}

inline bool SpinSensor::tracking() const {
  if (!m_syncEnabled || !hasFreshSample()) return false;
  return absoluteRate(m_smoothedDps) >= (float)m_minRateDps;
}

inline bool SpinSensor::setConfig(bool enabled, bool autoPitch, uint8_t radiusCm, uint16_t columnCentideg, uint16_t minRateDps) {
  if (!configAccepted(radiusCm, columnCentideg, minRateDps)) return false;
  m_syncEnabled = enabled;
  m_autoPitch = autoPitch;
  m_radiusCm = radiusCm;
  m_columnCentideg = columnCentideg;
  m_minRateDps = minRateDps;
  return true;
}

inline uint32_t SpinSensor::columnPeriodUs() const {
  if (!tracking()) return 0;
  const float rate = absoluteRate(m_smoothedDps);
  if (rate < 1.0f) return 0;
  const float degrees = (float)effectiveColumnCentideg() / 100.0f;
  float us = (degrees * 1000000.0f) / rate;
  if (us < (float)GYRO_COLUMN_MIN_US) us = (float)GYRO_COLUMN_MIN_US;
  if (us > (float)GYRO_COLUMN_MAX_US) us = (float)GYRO_COLUMN_MAX_US;
  return (uint32_t)(us + 0.5f);
}

inline bool SpinSensor::readRegister(uint8_t reg, uint8_t& value) {
  Wire.beginTransmission(GYRO_I2C_ADDRESS);
  Wire.write(reg);
  if (Wire.endTransmission(false) != 0) return false;
  if (Wire.requestFrom(GYRO_I2C_ADDRESS, (uint8_t)1) != 1) return false;
  value = (uint8_t)Wire.read();
  return true;
}

inline bool SpinSensor::writeRegister(uint8_t reg, uint8_t value) {
  Wire.beginTransmission(GYRO_I2C_ADDRESS);
  Wire.write(reg);
  Wire.write(value);
  return Wire.endTransmission() == 0;
}

inline bool SpinSensor::readAxis(int16_t& raw) {
  const uint8_t reg = (uint8_t)(MPU6050_REG_GYRO_XOUT_H + (GYRO_SPIN_AXIS * 2));
  Wire.beginTransmission(GYRO_I2C_ADDRESS);
  Wire.write(reg);
  if (Wire.endTransmission(false) != 0) return false;
  if (Wire.requestFrom(GYRO_I2C_ADDRESS, (uint8_t)2) != 2) return false;
  const uint8_t hi = (uint8_t)Wire.read();
  const uint8_t lo = (uint8_t)Wire.read();
  raw = (int16_t)(((uint16_t)hi << 8) | lo);
  return true;
}

inline bool SpinSensor::probeWhoAmI() {
  uint8_t who = 0;
  if (!readRegister(MPU6050_REG_WHO_AM_I, who)) return false;
  return who == MPU6050_WHO_AM_I_VALUE;
}

inline void SpinSensor::loseChip(uint32_t nowMs) {
  m_identified = false;
  m_haveSample = false;
  m_smoothedDps = 0.0f;
  m_phase = PhaseAbsent;
  m_lastAttemptMs = nowMs;
}

inline void SpinSensor::acceptSample(int16_t raw, uint32_t nowMs) {
  float dps = (float)raw / GYRO_LSB_PER_DPS;
  if (dps > (float)GYRO_FULL_SCALE_DPS) dps = (float)GYRO_FULL_SCALE_DPS;
  if (dps < -(float)GYRO_FULL_SCALE_DPS) dps = -(float)GYRO_FULL_SCALE_DPS;
  if (!m_haveSample) {
    m_smoothedDps = dps;
    m_haveSample = true;
  } else {
    m_smoothedDps += GYRO_SMOOTH_ALPHA * (dps - m_smoothedDps);
  }
  m_lastSampleMs = nowMs;
}

inline bool SpinSensor::begin() {
  Wire.setSDA(GYRO_I2C_SDA_PIN);
  Wire.setSCL(GYRO_I2C_SCL_PIN);
  Wire.begin();
  Wire.setClock(GYRO_I2C_CLOCK_HZ);
  m_wireReady = true;
  m_lastAttemptMs = millis();
  if (!probeWhoAmI()) {
    m_identified = false;
    m_phase = PhaseAbsent;
    return false;
  }
  if (!writeRegister(MPU6050_REG_PWR_MGMT_1, MPU6050_PWR_WAKE)) {
    loseChip(m_lastAttemptMs);
    return false;
  }
  m_identified = true;
  m_phase = PhaseWake;
  m_wakeMs = millis();
  return true;
}

inline void SpinSensor::poll(uint32_t nowMs, bool busHeld) {
  if (!m_wireReady) return;

  if (m_phase == PhaseAbsent) {
    if (nowMs - m_lastAttemptMs < GYRO_RETRY_PERIOD_MS) return;
    if (busHeld) return;
    m_lastAttemptMs = nowMs;
    if (!probeWhoAmI()) return;
    m_identified = true;
    m_phase = PhaseWriteWake;
    Serial.println("GY-521 answered at 0x68");
    return;
  }

  // One register write per call. The wake write is its own step so a
  // retry during the LED loop is a single transaction, same as a sample.
  if (m_phase == PhaseWriteWake) {
    if (busHeld) return;
    if (!writeRegister(MPU6050_REG_PWR_MGMT_1, MPU6050_PWR_WAKE)) {
      loseChip(nowMs);
      Serial.println("GY-521 wake failed; column timing stays fixed");
      return;
    }
    m_phase = PhaseWake;
    m_wakeMs = nowMs;
    return;
  }

  // One register write per call, after the datasheet wake delay.
  if (m_phase == PhaseWake) {
    if (nowMs - m_wakeMs < GYRO_WAKE_SETTLE_MS) return;
    if (busHeld) return;
    if (!writeRegister(MPU6050_REG_CONFIG, GYRO_DLPF_CFG)) {
      loseChip(nowMs);
      Serial.println("GY-521 DLPF write failed; column timing stays fixed");
      return;
    }
    m_phase = PhaseWriteFs;
    return;
  }

  if (m_phase == PhaseWriteFs) {
    if (busHeld) return;
    if (!writeRegister(MPU6050_REG_GYRO_CONFIG, GYRO_CONFIG_VALUE)) {
      loseChip(nowMs);
      Serial.println("GY-521 full-scale write failed; column timing stays fixed");
      return;
    }
    m_phase = PhaseWriteDiv;
    return;
  }

  if (m_phase == PhaseWriteDiv) {
    if (busHeld) return;
    if (!writeRegister(MPU6050_REG_SMPLRT_DIV, GYRO_SMPLRT_DIV)) {
      loseChip(nowMs);
      Serial.println("GY-521 sample-rate write failed; column timing stays fixed");
      return;
    }
    m_phase = PhaseReady;
    m_lastSampleMs = 0;
    Serial.println("GY-521 gyro running, ±2000 dps");
    return;
  }

  if (m_haveSample && (nowMs - m_lastSampleMs < GYRO_SAMPLE_PERIOD_MS)) return;
  if (busHeld) return;

  int16_t raw = 0;
  if (!readAxis(raw)) {
    loseChip(nowMs);
    Serial.println("GY-521 stopped answering; column timing stays fixed");
    return;
  }
  acceptSample(raw, nowMs);
}

#endif
