#include "sensor.h"
#include "config.h"
#include <Wire.h>
#include <SparkFun_VL53L1X.h>
#include "driver/gpio.h"

namespace {
  SFEVL53L1X  dev;
  uint16_t    bClosed = 0;   // FIXED resting baseline, recalibrated each boot (door B at rest / "closed")
  uint16_t    bOpen   = 0;   // ADAPTIVE 2nd baseline, learned at runtime; starts == bClosed
  uint16_t    loBand  = 0, hiBand = 0;

  void computeBand() {
    uint16_t lo = min(bClosed, bOpen), hi = max(bClosed, bOpen);
    loBand = (lo > STABLE_TOL_MM) ? (lo - STABLE_TOL_MM) : 0;
    hiBand = hi + STABLE_TOL_MM;
  }

  // Block until the distance holds within tolerance for STABILIZE_MS, then return it.
  // Heartbeats every 5 s so a flaky bus shows up as "0 valid reads"; bails after 40 s
  // instead of hanging forever.
  uint16_t calibrateBaseline(const char* label) {
    Serial.print(F("[cal] ")); Serial.print(label); Serial.println(F(" - hold still..."));
    uint16_t cand = 0;
    uint32_t lastChange = millis(), start = millis(), lastBeat = millis();
    uint32_t valid = 0;
    for (;;) {
      if (millis() - lastBeat >= 5000) {              // heartbeat: are reads even getting through?
        Serial.print(F("[cal] ... ")); Serial.print(valid); Serial.print(F(" valid reads so far, last="));
        Serial.print(cand); Serial.println(F(" mm"));
        lastBeat = millis();
      }
      if (millis() - start >= 40000) {                // don't hang forever on a flaky bus
        Serial.print(F("[cal] GAVE UP after 40s - only ")); Serial.print(valid);
        Serial.println(F(" valid reads (sensor reads too flaky -> improve wiring)"));
        return cand;
      }
      if (!dev.checkForDataReady()) { delay(5); continue; }
      uint16_t mm = dev.getDistance();
      uint8_t  st = dev.getRangeStatus();
      dev.clearInterrupt();
      if (st != 0) continue;
      valid++;
      if (abs((int)mm - (int)cand) > STABLE_TOL_MM) { cand = mm; lastChange = millis(); }
      else if (millis() - lastChange >= STABILIZE_MS) return cand;
    }
  }

  // One-step calibration: just the resting baseline. B-open is no longer calibrated
  // here - it self-learns at runtime (see Sensor::learnBOpen).
  void calibrateClosed() {
    Serial.println(F("[cal] calibrating resting scene - keep the doorway at rest, hold still"));
    bClosed = calibrateBaseline("resting scene");
    Serial.print(F("[cal] B-closed = ")); Serial.print(bClosed); Serial.println(F(" mm"));
  }
}

// Diagnostic: log every I2C address that ACKs. Distinguishes "loose wire / no
// power" (nothing answers, VL53L1X expected at 0x29) from a present-but-flaky sensor.
static uint8_t i2cScan(const char* tag) {
  Serial.print(F("[i2c] ")); Serial.print(tag); Serial.print(':');
  uint8_t found = 0;
  for (uint8_t addr = 1; addr < 127; addr++) {
    Wire.beginTransmission(addr);
    if (Wire.endTransmission() == 0) { Serial.print(F(" 0x")); Serial.print(addr, HEX); found++; }
  }
  Serial.println(found ? F("") : F(" none"));
  return found;
}

bool Sensor::begin() {
  gpio_hold_dis(XSHUT_GPIO);                          // release the night hold (if any)
  pinMode((int)INT_GPIO, INPUT_PULLUP);               // GPIO1 open-drain, idle high
  // Explicit XSHUT power-cycle so the sensor always starts from a known reset.
  pinMode(XSHUT_PIN, OUTPUT);
  digitalWrite(XSHUT_PIN, LOW);  delay(10);
  digitalWrite(XSHUT_PIN, HIGH); delay(10);           // VL53L1X boots ~1.2 ms after XSHUT release

  // Probe the raw idle state of the I2C lines BEFORE starting the bus. A powered,
  // connected breakout holds both lines HIGH via its pull-ups, beating the ESP32's
  // internal pulldown. LOW => no pull-up reaching that pin (no power / broken wire).
  pinMode(SDA_PIN, INPUT_PULLDOWN);
  pinMode(SCL_PIN, INPUT_PULLDOWN);
  delay(2);
  Serial.print(F("[i2c] idle lines: SDA=")); Serial.print(digitalRead(SDA_PIN) ? F("HIGH") : F("LOW"));
  Serial.print(F(" SCL="));                  Serial.println(digitalRead(SCL_PIN) ? F("HIGH") : F("LOW"));

  Wire.begin(SDA_PIN, SCL_PIN);
  Wire.setClock(50000);                               // VERY slow clock for a marginal / long bus (rise times)
  Wire.setTimeOut(1000);                              // tolerate VL53L1X clock-stretching during boot
  if (i2cScan("bus") == 0)                            // nothing answering at all -> electrical, not firmware
    Serial.println(F("[i2c] nothing on the bus - check power / GND / SDA21 / SCL22 / XSHUT"));

  bool ok = false;
  for (uint8_t t = 1; t <= 5 && !ok; t++) {           // retry init - a marginal bus may need a few attempts
    ok = (dev.begin() == 0);                          // 0 = OK; nonzero = error (SparkFun quirk)
    if (!ok) { Serial.print(F("[i2c] dev.begin() try ")); Serial.print(t); Serial.println(F("/5 failed")); delay(50); }
  }
  if (!ok) return false;
  Wire.setClock(50000);                               // ranging at the SAME 20 kHz that init succeeded at
  dev.setDistanceModeLong();
  dev.setTimingBudgetInMs(TIMING_BUDGET_MS);
  dev.setIntermeasurementPeriod(MEAS_PERIOD_MS);
  dev.setInterruptPolarityLow();                      // GPIO1 LOW when a measurement is ready
  dev.startRanging();
  return true;
}

void Sensor::powerDownForNight() {
  digitalWrite(XSHUT_PIN, LOW);                        // sensor off (~5 uA)
  gpio_hold_en(XSHUT_GPIO);                            // keep it low through deep sleep
  gpio_deep_sleep_hold_en();
}

bool Sensor::read(uint16_t& mm) {
  mm = dev.getDistance();
  uint8_t st = dev.getRangeStatus();
  dev.clearInterrupt();
  return (st == 0);                                   // only valid readings count
}

// A person always makes the beam SHORTER than the resting scene. A farther reading
// is a scene change (fed to the adaptive baseline), never counted as a pass.
bool Sensor::tooClose(uint16_t mm) {
  uint16_t lo = (loBand > BREAK_HYST_MM) ? (loBand - BREAK_HYST_MM) : 0;
  return (mm < lo);
}
bool Sensor::tooFar(uint16_t mm)  { return (mm > hiBand + BREAK_HYST_MM); }
bool Sensor::inBand(uint16_t mm)  { return (mm >= loBand && mm <= hiBand); }

const char* Sensor::whichB(uint16_t mm) {
  return (abs((int)mm - (int)bClosed) <= abs((int)mm - (int)bOpen)) ? "B-closed" : "B-open";
}

void Sensor::learnBOpen(uint16_t mm) {
  bOpen = mm;
  computeBand();
  Serial.print(F("[adapt] B-open learned = ")); Serial.print(mm);
  Serial.print(F(" mm (range ")); Serial.print(loBand); Serial.print(F("-"));
  Serial.print(hiBand); Serial.println(F(" mm)"));
}

// Calibrate the resting baseline now (blocking - the doorway must be at rest).
// Runs on every boot and on the runtime 'r' hotkey; nothing persists to flash, so
// the baseline can never go stale relative to the scene the sensor is looking at.
void Sensor::calibrate() {
  calibrateClosed();
  bOpen = bClosed;                                    // 2nd baseline starts equal; it adapts at runtime
  computeBand();
  Serial.print(F("[cal] range ")); Serial.print(loBand); Serial.print(F("-")); Serial.print(hiBand);
  Serial.println(F(" mm; passes = closer only, B-open adapts to a sustained far scene"));
}
