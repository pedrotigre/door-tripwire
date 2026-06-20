#include "sensor.h"
#include "config.h"
#include <Wire.h>
#include <SparkFun_VL53L1X.h>
#include <Preferences.h>
#include "driver/gpio.h"

namespace {
  SFEVL53L1X  dev;
  Preferences prefs;
  uint16_t    bClosed = 0;   // FIXED resting baseline, saved to flash (door B at rest / "closed")
  uint16_t    bOpen   = 0;   // ADAPTIVE 2nd baseline, learned at runtime; starts == bClosed
  uint16_t    loBand  = 0, hiBand = 0;

  void computeBand() {
    uint16_t lo = min(bClosed, bOpen), hi = max(bClosed, bOpen);
    loBand = (lo > STABLE_TOL_MM) ? (lo - STABLE_TOL_MM) : 0;
    hiBand = hi + STABLE_TOL_MM;
  }

  // Block until the distance holds within tolerance for STABILIZE_MS, then return it.
  uint16_t calibrateBaseline(const char* label) {
    Serial.print(F("[cal] ")); Serial.print(label); Serial.println(F(" - hold still..."));
    uint16_t cand = 0;
    uint32_t lastChange = millis();
    for (;;) {
      if (!dev.checkForDataReady()) { delay(5); continue; }
      uint16_t mm = dev.getDistance();
      uint8_t  st = dev.getRangeStatus();
      dev.clearInterrupt();
      if (st != 0) continue;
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

bool Sensor::begin() {
  gpio_hold_dis(XSHUT_GPIO);                          // release the night hold (if any)
  pinMode(XSHUT_PIN, OUTPUT); digitalWrite(XSHUT_PIN, HIGH);   // sensor on
  pinMode((int)INT_GPIO, INPUT_PULLUP);               // GPIO1 open-drain, idle high
  delay(10);
  Wire.begin(SDA_PIN, SCL_PIN);
  Wire.setClock(400000);

  if (dev.begin() != 0) return false;                 // 0 = OK; nonzero = error (SparkFun quirk)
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

void Sensor::loadOrCalibrate(bool morningWake) {
  prefs.begin("detector", false);
  if (prefs.isKey("bclosed")) {
    bClosed = prefs.getUShort("bclosed", 0);
    Serial.print(F("[cal] loaded B-closed = ")); Serial.print(bClosed); Serial.println(F(" mm (flash)"));
    if (!morningWake) {                               // a human just powered it - offer a redo
      Serial.println(F("[cal] press 'r' within 3s to recalibrate"));
      uint32_t t0 = millis(); bool recal = false;
      while (millis() - t0 < 3000) { if (Serial.available() && Serial.read() == 'r') { recal = true; break; } }
      if (recal) { calibrateClosed(); prefs.putUShort("bclosed", bClosed); }
    }
  } else {
    Serial.println(F("[cal] no saved baseline - calibrating once"));
    calibrateClosed();
    prefs.putUShort("bclosed", bClosed);
  }
  prefs.end();

  bOpen = bClosed;                                    // 2nd baseline starts equal; it adapts at runtime
  computeBand();
  Serial.print(F("[cal] range ")); Serial.print(loBand); Serial.print(F("-")); Serial.print(hiBand);
  Serial.println(F(" mm; passes = closer only, B-open adapts to a sustained far scene"));
}
