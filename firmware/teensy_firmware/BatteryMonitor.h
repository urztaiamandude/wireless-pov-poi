/*
 * INA219 pack monitor for the Teensy 4.1 sketch.
 *
 * Included by teensy_firmware.ino. Warnings cap LED brightness. A latched
 * cutoff can drive the D24V50F5 EN pin low after the pack stays under the
 * cutoff voltage. There is no BMS. The cutoff does not run when the bus
 * voltage is under 6 V (no pack, including USB / bench 5 V).
 *
 * Hardware assumption (confirm the shunt marking on the breakout):
 *   Common INA219 module with a 0.1 ohm shunt (silkscreen R100).
 *   I2C address 0x40 (A0 and A1 open).
 *   Teensy I2C0: SDA pin 18, SCL pin 19.
 *   VCC from 3.3 V or 5 V, whichever the module silkscreen allows.
 *   Vin+ on the battery side of the shunt, Vin- toward the D24V50F5,
 *   so positive current is current leaving the pack.
 *
 * Calibration (TI INA219 datasheet, same numbers as the Adafruit
 * 32 V / 2 A profile, which is what 4096 actually is):
 *   PGA ±320 mV, bus range 32 V, 12-bit, continuous shunt+bus.
 *   Config register 0x399F.
 *   Full-scale shunt voltage 0.32 V / 0.1 ohm = 3.2 A. Above that the
 *   current register overflows; bus voltage still reads.
 *   Current_LSB = 100 µA (max code 32767 ≈ 3.28 A).
 *   Cal = trunc(0.04096 / (Current_LSB * Rshunt))
 *       = trunc(0.04096 / (0.0001 * 0.1)) = 4096.
 *   Current register LSB = 100 µA. Power is V * I from those readings.
 *
 * The old comments in this file said 4096 was "10 A on a 0.004 ohm
 * shunt" and that getCurrent() was both 2.56 mA/bit and 0.1 A/bit.
 * Those comments disagreed with the formula and with 0x399F. 4096 is
 * the 0.1 ohm / 100 µA calibration, and current is raw * 0.0001 A.
 *
 * A different shunt (some boards are 0.01 ohm) scales current by
 * R_assumed / R_actual. Change kShuntOhms and kCalibration together.
 *
 * Pack: 3S 1300 mAh nominal. Percent is a voltage estimate, not coulomb
 * counting, and it sags under load. Below 6 V the reading is reported
 * but treated as "no pack" (bench 5 V rail, or an open XT60) so the
 * LED warning does not fire.
 */

#ifndef BATTERY_MONITOR_H
#define BATTERY_MONITOR_H

#if defined(__INTELLISENSE__) || defined(__clangd__)
  #include <cstdint>

  struct BatteryMonitorSerialShim {
    template <typename T>
    void println(const T&) {}
  };

  struct BatteryMonitorWireShim {
    void begin() {}
    void setClock(uint32_t) {}
    void setSDA(uint8_t) {}
    void setSCL(uint8_t) {}
    void beginTransmission(uint8_t) {}
    uint8_t endTransmission() { return 0; }
    void write(uint8_t) {}
    uint8_t requestFrom(uint8_t, uint8_t) { return 0; }
    int available() { return 0; }
    int read() { return 0; }
  };

  static BatteryMonitorSerialShim Serial;
  static BatteryMonitorWireShim Wire;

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

#ifndef BATTERY_I2C_SDA_PIN
#define BATTERY_I2C_SDA_PIN 18
#endif
#ifndef BATTERY_I2C_SCL_PIN
#define BATTERY_I2C_SCL_PIN 19
#endif

static const uint8_t INA219_ADDRESS = 0x40;

static const uint8_t INA219_REG_CONFIG = 0x00;
static const uint8_t INA219_REG_SHUNT_VOLT = 0x01;
static const uint8_t INA219_REG_BUS_VOLT = 0x02;
static const uint8_t INA219_REG_POWER = 0x03;
static const uint8_t INA219_REG_CURRENT = 0x04;
static const uint8_t INA219_REG_CALIB = 0x05;

// BRNG=32V, PGA=±320mV (gain /8), 12-bit bus, 12-bit shunt, continuous.
static const uint16_t INA219_CONFIG = 0x399F;

// 0.1 ohm shunt, Current_LSB 100 µA. See the file header.
static const float kIna219ShuntOhms = 0.1f;
static const float kIna219CurrentLsbA = 0.0001f;
static const uint16_t kIna219Calibration = 4096;

static const float kBatteryCapacityMahDefault = 1300.0f;
static const float kBatteryLowVoltsDefault = 10.5f;       // 3.5 V per cell
static const float kBatteryCriticalVoltsDefault = 9.6f;   // 3.2 V per cell
static const float kBatteryCutoffVoltsDefault = 9.0f;     // 3.0 V per cell
static const bool kBatteryCutoffEnabledDefault = true;
static const float kBatteryHysteresisVolts = 0.15f;
static const float kBatteryPackPresentVolts = 6.0f;       // below this: no 3S pack
static const uint32_t kBatterySamplePeriodMs = 1000;
static const uint32_t kBatteryRetryPeriodMs = 5000;
static const uint32_t kBatteryCutoffDebounceMs = 3000;
// Runtime limits are stored in centivolts. Above the no-pack floor, at most a full 3S pack.
static const int kBatteryCentiMin = 601;
static const int kBatteryCentiMax = 1260;

class BatteryMonitor {
public:
  bool begin();
  void poll(uint32_t nowMs);

  bool isPresent() const { return m_present; }
  // True between the bus-voltage read and the current read. The gyro
  // skips its own transaction while this is set so the two devices
  // never share a loop() pass on I2C0.
  bool i2cBusy() const { return m_step != StepIdle; }
  bool hasSample() const { return m_present && m_haveSample; }
  bool packPresent() const;
  float voltage() const { return m_haveSample ? m_voltageV : 0.0f; }
  float current() const { return m_haveSample ? m_currentA : 0.0f; }
  // Shunt register is 10 µV per bit, signed. Millivolts are that value / 100.
  // False when the chip is absent or a bus/current sample is in progress.
  bool readShuntMillivolts(int16_t& milliVolts);
  float power() const { return m_haveSample ? (m_voltageV * m_currentA) : 0.0f; }
  float percent() const { return m_haveSample ? m_percent : 0.0f; }
  int runtimeMinutes() const;
  bool isLow() const;
  bool isCritical() const;
  bool cutoffEnabled() const { return m_cutoffEnabled; }
  bool cutoffPending() const { return m_cutoffPending; }
  bool cutoffLatched() const { return m_cutoffLatched; }
  float cutoffVolts() const { return m_cutoffVolts; }

  // Rejects out-of-range values and leaves the previous limits in place.
  // Requires cutoff < critical < warn, each above 6.00 V and at most 12.60 V,
  // and capacity from 100 to 20000 mAh. A latched cutoff stays latched.
  bool setLimits(float warnVolts, float criticalVolts, float cutoffVolts, bool cutoffEnabled, float capacityMah);
  float capacityMah() const { return m_capacityMah; }
  float lowVolts() const { return m_lowVolts; }
  float criticalVolts() const { return m_criticalVolts; }

private:
  enum Step : uint8_t { StepIdle, StepReadBus, StepReadCurrent };

  bool configure();
  bool readRegister(uint8_t reg, uint16_t& value);
  void writeRegister(uint8_t reg, uint16_t value);
  void finishSample(uint32_t nowMs);
  void updateAlarms(uint32_t nowMs);
  static float percentFromVoltage(float volts);
  static int toCenti(float volts);
  static bool limitsAccepted(float warnVolts, float criticalVolts, float cutoffVolts, float capacityMah);

  Step m_step = StepIdle;
  bool m_wireReady = false;
  bool m_present = false;
  bool m_haveSample = false;
  bool m_low = false;
  bool m_critical = false;
  bool m_cutoffEnabled = kBatteryCutoffEnabledDefault;
  bool m_cutoffArmed = false;
  bool m_cutoffPending = false;
  bool m_cutoffLatched = false;
  uint32_t m_cutoffArmedMs = 0;
  uint32_t m_lastSampleMs = 0;
  uint32_t m_lastAttemptMs = 0;
  uint16_t m_busRaw = 0;

  float m_voltageV = 0.0f;
  float m_currentA = 0.0f;
  float m_percent = 0.0f;
  float m_capacityMah = kBatteryCapacityMahDefault;
  float m_lowVolts = kBatteryLowVoltsDefault;
  float m_criticalVolts = kBatteryCriticalVoltsDefault;
  float m_cutoffVolts = kBatteryCutoffVoltsDefault;
};

inline bool BatteryMonitor::begin() {
  Wire.setSDA(BATTERY_I2C_SDA_PIN);
  Wire.setSCL(BATTERY_I2C_SCL_PIN);
  Wire.begin();
  Wire.setClock(400000);
  m_wireReady = true;
  m_lastAttemptMs = millis();
  return configure();
}

inline bool BatteryMonitor::configure() {
  Wire.beginTransmission(INA219_ADDRESS);
  if (Wire.endTransmission() != 0) {
    m_present = false;
    m_haveSample = false;
    m_low = false;
    m_critical = false;
    m_cutoffArmed = false;
    m_cutoffPending = false;
    m_step = StepIdle;
    return false;
  }
  writeRegister(INA219_REG_CONFIG, INA219_CONFIG);
  writeRegister(INA219_REG_CALIB, kIna219Calibration);
  m_present = true;
  m_step = StepIdle;
  m_lastSampleMs = 0;
  return true;
}

inline void BatteryMonitor::poll(uint32_t nowMs) {
  if (!m_wireReady) return;

  if (!m_present) {
    if (nowMs - m_lastAttemptMs < kBatteryRetryPeriodMs) return;
    m_lastAttemptMs = nowMs;
    if (configure()) {
      Serial.println("INA219 answered at 0x40");
    }
    return;
  }

  if (m_step == StepIdle) {
    if (m_haveSample && (nowMs - m_lastSampleMs < kBatterySamplePeriodMs)) return;
    m_step = StepReadBus;
  }

  // One I2C transaction per call so a POV frame is not stalled for a full read.
  if (m_step == StepReadBus) {
    if (!readRegister(INA219_REG_BUS_VOLT, m_busRaw)) {
      m_present = false;
      m_haveSample = false;
      m_low = false;
      m_critical = false;
      m_cutoffArmed = false;
      m_cutoffPending = false;
      m_step = StepIdle;
      m_lastAttemptMs = nowMs;
      Serial.println("INA219 stopped answering; battery monitor off");
      return;
    }
    m_step = StepReadCurrent;
    return;
  }

  uint16_t currentRaw = 0;
  if (!readRegister(INA219_REG_CURRENT, currentRaw)) {
    m_present = false;
    m_haveSample = false;
    m_low = false;
    m_critical = false;
    m_cutoffArmed = false;
    m_cutoffPending = false;
    m_step = StepIdle;
    m_lastAttemptMs = nowMs;
    Serial.println("INA219 stopped answering; battery monitor off");
    return;
  }

  // Bus voltage: bits 15:3, 4 mV LSB. Bit 0 is the math-overflow flag.
  const bool overflow = (m_busRaw & 0x0001) != 0;
  m_voltageV = ((m_busRaw >> 3) * 4) / 1000.0f;
  if (overflow) {
    m_currentA = 0.0f;
  } else {
    m_currentA = (float)((int16_t)currentRaw) * kIna219CurrentLsbA;
  }
  m_percent = percentFromVoltage(m_voltageV);
  m_haveSample = true;
  finishSample(nowMs);
}

inline void BatteryMonitor::finishSample(uint32_t nowMs) {
  m_lastSampleMs = nowMs;
  m_step = StepIdle;
  updateAlarms(nowMs);
}

inline void BatteryMonitor::updateAlarms(uint32_t nowMs) {
  const bool wasLow = m_low;
  const bool wasCritical = m_critical;
  if (m_voltageV < kBatteryPackPresentVolts) {
    m_low = false;
    m_critical = false;
    if (!m_cutoffLatched) {
      m_cutoffArmed = false;
      m_cutoffPending = false;
    }
  } else {
    if (m_critical) {
      if (m_voltageV > m_criticalVolts + kBatteryHysteresisVolts) m_critical = false;
    } else if (m_voltageV < m_criticalVolts) {
      m_critical = true;
    }
    if (m_low) {
      if (m_voltageV > m_lowVolts + kBatteryHysteresisVolts) m_low = false;
    } else if (m_voltageV < m_lowVolts) {
      m_low = true;
    }
    if (m_critical) m_low = true;

    // Under 6 V is not a pack, so it never starts this timer. A reading
    // back above the cutoff clears it. Once latched, voltage rebound does not.
    if (m_cutoffLatched) {
      m_cutoffPending = false;
    } else if (!m_cutoffEnabled || m_voltageV >= m_cutoffVolts) {
      m_cutoffArmed = false;
      m_cutoffPending = false;
    } else {
      if (!m_cutoffArmed) {
        m_cutoffArmed = true;
        m_cutoffArmedMs = nowMs;
      }
      if ((uint32_t)(nowMs - m_cutoffArmedMs) >= kBatteryCutoffDebounceMs) {
        m_cutoffLatched = true;
        m_cutoffPending = false;
        m_cutoffArmed = false;
        Serial.println("Battery cutoff latched");
      } else {
        m_cutoffPending = true;
      }
    }
  }
  if (!wasCritical && m_critical) {
    Serial.println("Battery critical: brightness cap and blink");
  } else if (!wasLow && m_low) {
    Serial.println("Battery low: brightness capped");
  } else if (wasLow && !m_low) {
    Serial.println("Battery above warning threshold");
  }
}

inline bool BatteryMonitor::packPresent() const {
  return m_present && m_haveSample && m_voltageV >= kBatteryPackPresentVolts;
}

inline bool BatteryMonitor::isLow() const {
  return packPresent() && m_low;
}

inline bool BatteryMonitor::isCritical() const {
  return packPresent() && m_critical;
}

inline int BatteryMonitor::runtimeMinutes() const {
  if (!packPresent()) return -1;
  if (m_currentA < 0.05f) return -1;
  const float remainingMah = m_capacityMah * (m_percent / 100.0f);
  const float minutes = (remainingMah / (m_currentA * 1000.0f)) * 60.0f;
  if (minutes <= 0.0f) return 0;
  if (minutes > 30000.0f) return 30000;
  return (int)(minutes + 0.5f);
}

inline int BatteryMonitor::toCenti(float volts) {
  if (volts <= 0.0f) return 0;
  const float scaled = volts * 100.0f + 0.5f;
  if (scaled > 20000.0f) return 20000;
  return (int)scaled;
}

inline bool BatteryMonitor::limitsAccepted(float warnVolts, float criticalVolts, float cutoffVolts, float capacityMah) {
  const int warn = toCenti(warnVolts);
  const int critical = toCenti(criticalVolts);
  const int cutoff = toCenti(cutoffVolts);
  if (warn < kBatteryCentiMin || warn > kBatteryCentiMax) return false;
  if (critical < kBatteryCentiMin || critical > kBatteryCentiMax) return false;
  if (cutoff < kBatteryCentiMin || cutoff > kBatteryCentiMax) return false;
  if (!(cutoff < critical && critical < warn)) return false;
  if (capacityMah < 100.0f || capacityMah > 20000.0f) return false;
  return true;
}

inline bool BatteryMonitor::setLimits(float warnVolts, float criticalVolts, float cutoffVolts, bool cutoffEnabled, float capacityMah) {
  if (!limitsAccepted(warnVolts, criticalVolts, cutoffVolts, capacityMah)) return false;
  m_lowVolts = toCenti(warnVolts) / 100.0f;
  m_criticalVolts = toCenti(criticalVolts) / 100.0f;
  m_cutoffVolts = toCenti(cutoffVolts) / 100.0f;
  m_capacityMah = (float)((int)(capacityMah + 0.5f));
  m_cutoffEnabled = cutoffEnabled;
  if (!m_cutoffEnabled && !m_cutoffLatched) {
    m_cutoffArmed = false;
    m_cutoffPending = false;
  }
  return true;
}

inline float BatteryMonitor::percentFromVoltage(float volts) {
  // Rough 3S curve from pack voltage. Not a coulomb counter.
  // 12.6 V is full (4.2 V/cell). 9.0 V is empty (3.0 V/cell).
  static const float kVolts[] = {
    12.6f, 12.3f, 12.0f, 11.7f, 11.4f, 11.1f, 10.8f, 10.5f, 9.9f, 9.0f
  };
  static const float kPct[] = {
    100.0f, 90.0f, 75.0f, 55.0f, 35.0f, 20.0f, 12.0f, 8.0f, 4.0f, 0.0f
  };
  const int n = 10;
  if (volts >= kVolts[0]) return 100.0f;
  if (volts <= kVolts[n - 1]) return 0.0f;
  for (int i = 0; i < n - 1; i++) {
    if (volts <= kVolts[i] && volts >= kVolts[i + 1]) {
      const float span = kVolts[i] - kVolts[i + 1];
      const float t = (kVolts[i] - volts) / span;
      return kPct[i] + (kPct[i + 1] - kPct[i]) * t;
    }
  }
  return 0.0f;
}

inline bool BatteryMonitor::readRegister(uint8_t reg, uint16_t& value) {
  Wire.beginTransmission(INA219_ADDRESS);
  Wire.write(reg);
  if (Wire.endTransmission() != 0) return false;
  if (Wire.requestFrom(INA219_ADDRESS, (uint8_t)2) != 2) return false;
  if (Wire.available() < 2) return false;
  const uint16_t hi = (uint16_t)Wire.read();
  const uint16_t lo = (uint16_t)Wire.read();
  value = (hi << 8) | lo;
  return true;
}

inline bool BatteryMonitor::readShuntMillivolts(int16_t& milliVolts) {
  if (!m_present || m_step != StepIdle) return false;
  uint16_t raw = 0;
  if (!readRegister(INA219_REG_SHUNT_VOLT, raw)) return false;
  milliVolts = (int16_t)((int16_t)raw / 100);
  return true;
}

inline void BatteryMonitor::writeRegister(uint8_t reg, uint16_t value) {
  Wire.beginTransmission(INA219_ADDRESS);
  Wire.write(reg);
  Wire.write((uint8_t)((value >> 8) & 0xFF));
  Wire.write((uint8_t)(value & 0xFF));
  Wire.endTransmission();
}

#endif // BATTERY_MONITOR_H
