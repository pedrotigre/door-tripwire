#pragma once
#include <Arduino.h>

// VL53L1X + the "scene model". Owns the sensor, the baselines, and persistence.
// One FIXED saved baseline (B-closed) + one ADAPTIVE baseline (B-open) that is
// learned at runtime. Detection logic lives in the detector; this just answers
// "is this reading at a baseline, CLOSER than it (a person), or FARTHER (a scene
// change)?".
namespace Sensor {
  bool begin();                            // bring up board pins + I2C + sensor (continuous ranging)
  void powerDownForNight();                // XSHUT low + hold it through deep sleep
  bool read(uint16_t& mm);                 // true + mm for a valid fresh reading; false if invalid

  void loadOrCalibrate(bool morningWake);  // load the saved B-closed, or calibrate it once (one step)
  void learnBOpen(uint16_t mm);            // adaptive: adopt mm as the 2nd (open) baseline + recompute range

  bool tooClose(uint16_t mm);              // CLOSER than the range -> a person candidate (the only direction that counts)
  bool tooFar(uint16_t mm);                // FARTHER than the range -> a scene change, never a person
  bool inBand(uint16_t mm);                // at a resting baseline
  const char* whichB(uint16_t mm);         // nearest baseline label (for logging)
}
