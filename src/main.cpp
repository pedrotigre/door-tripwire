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
//  and the ESP32 deep-sleeps until morning. B-closed is recalibrated fresh on
//  every boot (nothing persists to flash, so it can never go stale).
//
//  Button (one button on BUTTON_PIN, see config.h for the timings):
//    - double-click  -> recalibrate the resting baseline (also serial 'r')
//    - long-press     -> turn OFF (manual deep sleep; tap to wake)
//    - tap            -> wake from a manual OFF (any press wakes; a tap avoids
//                        the GPIO0 download-mode trap a long hold would hit)
//  A lone tap while running does nothing. NIGHT ALWAYS WINS: tapping awake during
//  night hours boots, sees it is night, and re-sleeps until morning.
//
//  Log format: every line is tagged - [boot] [time] [cal] [adapt] [ready]
//  [pass] [event] [alexa] [night] [off] - so the serial stream stays greppable.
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

// Manual OFF (long-press): sensor off + ESP32 deep-sleep until the button is
// pressed again (ext0 wakes on LOW). No timer is armed, so it stays off until a
// tap - unlike goToNightSleep, which wakes itself in the morning. Never returns.
// The caller MUST have waited for button release first (ext0 is level-triggered,
// so a still-pressed button would wake it immediately).
static void goToOff() {
  Serial.println(F("[off] manual power off - tap the button to wake")); Serial.flush();
  Sensor::powerDownForNight();                        // sensor off + hold XSHUT low through sleep
  esp_sleep_enable_ext0_wakeup(BUTTON_GPIO, 0);       // wake when the button pulls the pin LOW
  esp_deep_sleep_start();
}

// Recalibrate the resting baseline on demand (serial 'r' or double-click). Blocks
// on "hold still" inside Sensor::calibrate(), so step clear of the doorway first.
static void recalibrate() {
  Serial.println(F("[cal] recalibrate requested"));
  Sensor::calibrate();
  Detector::reset();                                  // drop any half-counted pass across the recalibration
  Serial.println(F("[ready] watching"));
}

// One button, three gestures. Blocks for the duration of the press it is reading
// (at most BTN_LONGPRESS_MS, or +BTN_DBLCLICK_MS waiting for a 2nd click), then
// returns. Each gesture waits for release so one push can't re-fire.
enum Gesture { BTN_NONE, BTN_TAP, BTN_DOUBLE, BTN_LONG };
static Gesture readGesture() {
  if (digitalRead(BUTTON_PIN) != LOW) return BTN_NONE;
  delay(BTN_DEBOUNCE_MS);                                         // debounce the press edge
  if (digitalRead(BUTTON_PIN) != LOW) return BTN_NONE;           // bounce/noise, not a real press

  uint32_t pressStart = millis();                               // measure how long it is held
  while (digitalRead(BUTTON_PIN) == LOW) {
    if (millis() - pressStart >= BTN_LONGPRESS_MS) {            // held long enough -> long-press
      while (digitalRead(BUTTON_PIN) == LOW) delay(10);         // wait for release (clean ext0 sleep)
      return BTN_LONG;
    }
    delay(5);
  }

  uint32_t firstRelease = millis();                            // short press: look for a 2nd within the window
  while (millis() - firstRelease < BTN_DBLCLICK_MS) {
    if (digitalRead(BUTTON_PIN) == LOW) {
      delay(BTN_DEBOUNCE_MS);
      while (digitalRead(BUTTON_PIN) == LOW) delay(10);         // wait for release
      return BTN_DOUBLE;
    }
    delay(5);
  }
  return BTN_TAP;                                              // single short press, no follow-up
}

void setup() {
  Serial.begin(115200);
  setCpuFrequencyMhz(80);                              // Wi-Fi needs >=80; far less draw than 240
  pinMode(BUTTON_PIN, INPUT_PULLUP);                   // recalibrate button, idle high

  esp_sleep_wakeup_cause_t cause = esp_sleep_get_wakeup_cause();
  Serial.println(F("\n=== VL53L1X presence counter ==="));
  Serial.print(F("[boot] "));
  Serial.println(cause == ESP_SLEEP_WAKEUP_TIMER ? F("morning wake (deep-sleep timer)")
               : cause == ESP_SLEEP_WAKEUP_EXT0  ? F("button wake (tap from manual off)")
               : F("cold / manual boot"));

  if (!Sensor::begin()) { Serial.println(F("[boot] ERROR: VL53L1X init failed - check wiring")); while (1) delay(1000); }

  Serial.print(F("[time] NTP sync (UTC-3)... "));
  Serial.println(Net::syncTime() ? F("ok") : F("FAILED - running always-on (no night gating)"));

  Sensor::calibrate();                                // fresh B-closed every boot (blocking); 'r' in loop() redoes it live

  if (Net::isNight()) goToNightSleep();                // never returns

  Detector::reset();
  Serial.print(F("[ready] watching - announce after ")); Serial.print(TRIGGER_COUNT);
  Serial.print(F(" passes / ")); Serial.print(COUNT_WINDOW_MS / 60000); Serial.println(F(" min"));
}

void loop() {
  if (Serial.available() && Serial.read() == 'r') recalibrate();  // serial shortcut for recalibrate
  switch (readGesture()) {
    case BTN_DOUBLE: recalibrate(); break;                        // double-click -> recalibrate
    case BTN_LONG:   goToOff();     break;                        // long-press -> off (never returns)
    case BTN_TAP:    break;                                       // lone tap while running = no-op
    default:         break;
  }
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
