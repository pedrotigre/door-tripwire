#pragma once
#include <Arduino.h>

// ============================================================================
//  Central config: pins + all tunable constants. No code lives here.
// ============================================================================

// ---- Pins (VL53L1X wiring) ----
constexpr int        SDA_PIN    = 21;            // I2C data
constexpr int        SCL_PIN    = 22;            // I2C clock
constexpr gpio_num_t INT_GPIO   = GPIO_NUM_33;   // sensor GPIO1 (data-ready) -> ESP32, wakes us
constexpr gpio_num_t XSHUT_GPIO = GPIO_NUM_25;   // sensor XSHUT (power-down)
constexpr int        XSHUT_PIN  = 25;
constexpr int        BUTTON_PIN = 0;             // user button: onboard BOOT btn = GPIO0, pressed = LOW (idle high via the board's pull-up)
constexpr gpio_num_t BUTTON_GPIO = GPIO_NUM_0;   // same pin as gpio_num_t, for ext0 deep-sleep wake (GPIO0 is RTC-capable)

// ---- Button gestures (one button, three actions; see main.cpp) ----
// Onboard GPIO0 is a strapping pin, so WAKE is a quick TAP (not a hold) to avoid
// booting into download mode. OFF is a deliberate long-press so a stray bump can't
// silently shut down an unattended counter.
//   double-click -> recalibrate    long-press -> off (deep sleep)    tap -> wake
constexpr uint32_t BTN_DEBOUNCE_MS  = 30;        // ignore contact bounce shorter than this
constexpr uint32_t BTN_LONGPRESS_MS = 1500;      // hold at least this long to count as a long-press (off)
constexpr uint32_t BTN_DBLCLICK_MS  = 400;       // a 2nd press within this of the 1st release = double-click

// ---- Detection tunables ----
constexpr uint16_t STABLE_TOL_MM      = 75;      // +/- band around a baseline that counts as "at that scene"
constexpr uint16_t BREAK_HYST_MM      = 40;      // a break must clear the band by this much more (noise margin)
constexpr uint16_t TIMING_BUDGET_MS   = 100;     // VL53L1X integration time per measurement
constexpr uint16_t MEAS_PERIOD_MS     = 110;     // detection rate - the #1 battery lever to tune after install
constexpr uint8_t  BREAK_CONFIRM      = 2;       // consecutive out-of-band samples needed to trust a break (glitch filter)
constexpr uint32_t STABILIZE_MS       = 10000;   // a calibration reading must hold this long to be trusted
constexpr uint32_t ADAPT_HOLD_MS      = 30000;   // a sustained FAR scene must hold this long to become the adaptive B-open
constexpr uint32_t PASS_RETURN_MS     = 7000;    // a crossing must return to the band within this, else dropped (door A)
constexpr uint32_t CLEAR_DEBOUNCE_MS  = 4000;    // continuous clear needed to finalize one event
constexpr uint32_t MAX_EVENT_MS       = 15000;   // a burst longer/busier than this = a door, not a person -> dropped
constexpr uint8_t  TRIGGER_COUNT      = 4;       // announce after this many events...
constexpr uint32_t COUNT_WINDOW_MS    = 10UL * 60 * 1000;  // ...within this rolling window (10 min)
constexpr uint32_t SAFETY_WAKE_MS     = 2000;    // backstop light-sleep wake if data-ready ever goes quiet

// ---- Day / night gating (fixed-offset timezone, no DST; set TZ_LOCAL for your zone) ----
constexpr int  DAY_START_HOUR = 7;               // active 07:00 .. 00:00 (midnight) local
constexpr int  DAY_END_HOUR   = 24;              // 24 = midnight (end of the active window); sleeps 00:00 .. 07:00
constexpr char TZ_LOCAL[]     = "<-03>3";        // POSIX TZ string (here UTC-3, no DST); e.g. US Eastern = "EST5EDT,M3.2.0,M11.1.0"
constexpr char NTP_SERVER[]   = "pool.ntp.org";

// ---- Announcement ---- (ANNOUNCE_TEXT lives in secrets.h: a custom message can reveal context, so it stays out of git)
constexpr uint32_t ANNOUNCE_COOLDOWN_MS = 10000;             // at most one announce / 10 s
constexpr uint32_t WIFI_TIMEOUT_MS      = 15000;             // give up joining Wi-Fi after this

// ---- Debug ----
constexpr bool DEBUG_READINGS = false;           // set true to log every reading (mm + CLOSE/rest/far) when debugging
