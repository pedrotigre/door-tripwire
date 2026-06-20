#pragma once
#include <Arduino.h>

// Connectivity + time: Wi-Fi is only ever up briefly here (NTP sync, announce).
// Also owns the day/night clock since that's derived from the synced time.
namespace Net {
  bool     syncTime();           // Wi-Fi up, NTP sync (local TZ), Wi-Fi down; true if time is set
  bool     isNight();            // outside DAY_START..DAY_END (false if time unknown -> fail-safe day)
  uint32_t secsUntilDayStart();  // seconds until the next DAY_START_HOUR
  void     announce();           // Wi-Fi up, fire Voice Monkey, Wi-Fi down (honours the cooldown)
}
