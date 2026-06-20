#include <Arduino.h>
#include "config.h"
#include "sensor.h"
#include "net.h"
#include "detector.h"
#include "esp_sleep.h"

// ============================================================================
//  Battery-minded VL53L1X presence counter. Thin orchestration only - the work
//  lives in sensor / net / detector. See include/config.h for all the knobs.
//
//  Power: Wi-Fi off except to sync time / announce; CPU at 80 MHz; the sensor
//  drives the loop (one reading per measurement). At night the sensor powers off
//  and the ESP32 deep-sleeps until morning. Calibration persists in flash.
//
//  Log format: every line is tagged - [boot] [time] [cal] [adapt] [ready]
//  [pass] [event] [alexa] [night] - so the serial stream stays greppable.
// ============================================================================

// Wait for the sensor's next data-ready (INT pulled low), capped by a safety timeout.
// NOTE: per-measurement LIGHT SLEEP was removed - it corrupted the UART on every wake
// (a stream of garbage bytes) and destabilised millis()/the loop (a log flood), and on
// this DevKit it saved no usable power anyway (the ~10 mA board floor masks the ~0.8 mA
// gain). Re-add light sleep on a low-power board, handling the console UART across
// sleep. Night DEEP sleep is separate and unaffected (see goToNightSleep).
static void waitForReading() {
  uint32_t start = millis();
  while (digitalRead((int)INT_GPIO) == HIGH && (millis() - start) < SAFETY_WAKE_MS) delay(2);
}

// Sensor off + ESP32 deep-sleep on a timer until DAY_START_HOUR. Never returns
// (the chip resets at morning and re-runs setup()).
static void goToNightSleep() {
  uint32_t secs = Net::secsUntilDayStart();
  Serial.print(F("[night] sensor off, deep-sleeping ~")); Serial.print(secs / 60);
  Serial.println(F(" min until morning")); Serial.flush();
  Sensor::powerDownForNight();
  esp_sleep_enable_timer_wakeup((uint64_t)secs * 1000000ULL);
  esp_deep_sleep_start();
}

void setup() {
  Serial.begin(115200);
  setCpuFrequencyMhz(80);                              // Wi-Fi needs >=80; far less draw than 240

  bool morningWake = (esp_sleep_get_wakeup_cause() == ESP_SLEEP_WAKEUP_TIMER);
  Serial.println(F("\n=== VL53L1X presence counter ==="));
  Serial.print(F("[boot] ")); Serial.println(morningWake ? F("morning wake (deep-sleep timer)") : F("cold / manual boot"));

  if (!Sensor::begin()) { Serial.println(F("[boot] ERROR: VL53L1X init failed - check wiring")); while (1) delay(1000); }

  Serial.print(F("[time] NTP sync (UTC-3)... "));
  Serial.println(Net::syncTime() ? F("ok") : F("FAILED - running always-on (no night gating)"));

  Sensor::loadOrCalibrate(morningWake);

  if (Net::isNight()) goToNightSleep();                // never returns

  Detector::reset();
  Serial.print(F("[ready] watching - announce after ")); Serial.print(TRIGGER_COUNT);
  Serial.print(F(" passes / ")); Serial.print(COUNT_WINDOW_MS / 60000); Serial.println(F(" min"));
}

void loop() {
  if (Detector::isIdle() && Net::isNight()) goToNightSleep();   // nightfall while idle
  waitForReading();
  uint16_t mm;
  if (Sensor::read(mm)) {
    if (DEBUG_READINGS) {
      Serial.print(F("[dbg] ")); Serial.print(mm); Serial.print(F(" mm - "));
      Serial.println(Sensor::tooClose(mm) ? F("CLOSE") : Sensor::tooFar(mm) ? F("far")
                   : Sensor::inBand(mm) ? F("rest") : F("edge"));
    }
    Detector::feed(mm, millis());
  }
}
