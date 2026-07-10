#include "detector.h"
#include "config.h"
#include "sensor.h"
#include "net.h"

namespace {
  enum State { ARMED, TRACKING, SETTLING, WAIT_RETURN };
  State    state         = ARMED;
  uint32_t eventStartMs  = 0;    // when the current crossing/burst started
  uint32_t settleStartMs = 0;    // when the current clear-debounce began
  uint8_t  breakHits     = 0;    // consecutive too-close samples so far

  uint16_t adaptCand  = 0;       // candidate sustained-far scene for the adaptive B-open
  uint32_t adaptStart = 0;       // when adaptCand was first seen

  uint32_t eventTimes[TRIGGER_COUNT];
  uint8_t  eventCount = 0;

  void registerEvent() {
    uint32_t now = millis();
    uint8_t kept = 0;
    for (uint8_t i = 0; i < eventCount; i++)
      if (now - eventTimes[i] < COUNT_WINDOW_MS) eventTimes[kept++] = eventTimes[i];
    eventCount = kept;
    if (eventCount < TRIGGER_COUNT) eventTimes[eventCount++] = now;

    Serial.print(F("[event] #")); Serial.print(eventCount);
    Serial.print(F("/")); Serial.print(TRIGGER_COUNT); Serial.println(F(" in window"));

    if (eventCount >= TRIGGER_COUNT) {
      Serial.print(F("[event] ")); Serial.print(TRIGGER_COUNT); Serial.println(F(" reached - announcing"));
      Net::announce();
      eventCount = 0;
    }
  }

  // Adaptive 2nd baseline: a FAR scene (never a person) that holds steady for
  // ADAPT_HOLD_MS while idle becomes B-open. People are closer + transient, so they
  // never qualify; a closer-sustained reading is an obstruction, never a baseline.
  void adaptBOpen(uint16_t mm, uint32_t now) {
    if (state == ARMED && Sensor::tooFar(mm)) {
      if (adaptCand == 0 || abs((int)mm - (int)adaptCand) > STABLE_TOL_MM) { adaptCand = mm; adaptStart = now; }
      else if (now - adaptStart >= ADAPT_HOLD_MS) { Sensor::learnBOpen(adaptCand); adaptCand = 0; }
    } else {
      adaptCand = 0;
    }
  }
}

void Detector::reset() { state = ARMED; breakHits = 0; eventCount = 0; adaptCand = 0; }
bool Detector::isIdle() { return state == ARMED; }

void Detector::feed(uint16_t mm, uint32_t now) {
  adaptBOpen(mm, now);                       // learn the 2nd baseline from sustained far scenes

  bool broken = Sensor::tooClose(mm);        // a pass is only ever CLOSER than the baseline

  switch (state) {
    case ARMED:
      if (broken) { if (++breakHits >= BREAK_CONFIRM) {
        breakHits = 0; eventStartMs = now;
        Serial.print(F("[pass] beam broken @ ")); Serial.print(mm); Serial.println(F(" mm"));
        state = TRACKING;
      } } else breakHits = 0;
      break;

    case TRACKING:
      if (!broken) {                            // person left - beam cleared (rest, edge, or far)
        Serial.print(F("[pass] beam clear @ ")); Serial.print(mm);
        Serial.print(F(" mm (")); Serial.print(Sensor::whichB(mm));
        Serial.print(F(") - settling ")); Serial.print(CLEAR_DEBOUNCE_MS / 1000); Serial.println(F("s"));
        settleStartMs = now; state = SETTLING;
      } else if (now - eventStartMs >= PASS_RETURN_MS) {
        Serial.print(F("[pass] dropped: still blocked after ")); Serial.print(PASS_RETURN_MS / 1000);
        Serial.println(F("s (sustained obstruction)"));
        state = WAIT_RETURN;
      }
      break;

    case SETTLING:
      if (broken) { if (++breakHits >= BREAK_CONFIRM) {
        breakHits = 0;
        if (now - eventStartMs >= MAX_EVENT_MS) {
          Serial.print(F("[pass] dropped: busy >")); Serial.print(MAX_EVENT_MS / 1000);
          Serial.println(F("s (a door, not a person)"));
          state = WAIT_RETURN;
        } else {
          Serial.print(F("[pass] crossed again @ ")); Serial.print(mm);
          Serial.print(F(" mm - same event, 4s clear restarts (")); Serial.print((now - eventStartMs) / 1000);
          Serial.print(F("/")); Serial.print(MAX_EVENT_MS / 1000); Serial.println(F("s to door)"));
          state = TRACKING;
        }
      } } else {
        breakHits = 0;
        if (now - settleStartMs >= CLEAR_DEBOUNCE_MS) { registerEvent(); state = ARMED; }
      }
      break;

    case WAIT_RETURN:
      if (!broken) {                            // obstruction gone (rest, edge, or far) - watch again
        Serial.print(F("[pass] cleared @ ")); Serial.print(mm); Serial.println(F(" mm - re-armed"));
        state = ARMED;
      }
      break;
  }
}
