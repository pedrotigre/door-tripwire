#pragma once
#include <Arduino.h>

// The detection brain: the ARMED/TRACKING/SETTLING/WAIT_RETURN state machine and
// the rolling event counter. Fed one fresh reading per measurement; calls
// Net::announce() when TRIGGER_COUNT events land inside the window.
namespace Detector {
  void reset();                          // -> ARMED, clear the event tally
  void feed(uint16_t mm, uint32_t now);  // run one valid reading through the state machine
  bool isIdle();                         // true when ARMED (safe moment to drop into night sleep)
}
