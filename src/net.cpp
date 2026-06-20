#include "net.h"
#include "config.h"
#include "secrets.h"
#include <WiFi.h>
#include <HTTPClient.h>
#include <WiFiClientSecure.h>
#include <time.h>

namespace {
  bool     timeValid = false;
  uint32_t lastAnnounceMs = 0;

  bool wifiConnect() {
    if (strlen(WIFI_SSID) == 0) return false;
    WiFi.mode(WIFI_STA);
    WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
    uint32_t start = millis();
    while (WiFi.status() != WL_CONNECTED && millis() - start < WIFI_TIMEOUT_MS) delay(100);
    return WiFi.status() == WL_CONNECTED;
  }
  void wifiOff() { WiFi.disconnect(true, false); WiFi.mode(WIFI_OFF); }

  String urlEncode(const char* s) {
    String out;
    for (size_t i = 0; s[i] != '\0'; i++) {
      char c = s[i];
      if (isalnum((unsigned char)c) || c == '-' || c == '_' || c == '.' || c == '~') out += c;
      else { char buf[4]; snprintf(buf, sizeof(buf), "%%%02X", (unsigned char)c); out += buf; }
    }
    return out;
  }
}

bool Net::syncTime() {
  if (!wifiConnect()) { wifiOff(); timeValid = false; return false; }
  configTzTime(TZ_LOCAL, NTP_SERVER);
  struct tm ti;
  timeValid = getLocalTime(&ti, 8000);                // wait up to 8 s for the first sync
  wifiOff();
  return timeValid;
}

bool Net::isNight() {
  if (!timeValid) return false;                       // unknown -> fail-safe to "day"
  time_t now = time(nullptr);
  struct tm ti; localtime_r(&now, &ti);
  return (ti.tm_hour < DAY_START_HOUR || ti.tm_hour >= DAY_END_HOUR);
}

uint32_t Net::secsUntilDayStart() {
  time_t now = time(nullptr);
  struct tm ti; localtime_r(&now, &ti);
  int nowSecs = ti.tm_hour * 3600 + ti.tm_min * 60 + ti.tm_sec;
  int delta = DAY_START_HOUR * 3600 - nowSecs;
  if (delta <= 0) delta += 24 * 3600;
  return (uint32_t)delta;
}

void Net::announce() {
  if (strlen(VOICE_MONKEY_TOKEN) == 0) { Serial.println(F("[alexa] skipped: no token set")); return; }
  uint32_t now = millis();
  if (lastAnnounceMs != 0 && now - lastAnnounceMs < ANNOUNCE_COOLDOWN_MS) {
    Serial.println(F("[alexa] skipped: within cooldown")); return;
  }
  lastAnnounceMs = now;

  Serial.println(F("[alexa] connecting Wi-Fi..."));
  if (!wifiConnect()) { Serial.println(F("[alexa] FAILED: no Wi-Fi")); wifiOff(); return; }
  Serial.print(F("[alexa] Wi-Fi up, IP ")); Serial.println(WiFi.localIP());

  String url = String("https://api-v3.voicemonkey.io/announce?token=") + VOICE_MONKEY_TOKEN
             + "&device=" + urlEncode(VOICE_MONKEY_DEVICE) + "&speech=" + urlEncode(ANNOUNCE_TEXT);

  WiFiClientSecure client; client.setInsecure();
  HTTPClient http; http.setConnectTimeout(5000); http.setTimeout(5000);
  if (http.begin(client, url)) {
    int code = http.GET();
    if (code > 0) { Serial.print(F("[alexa] HTTP ")); Serial.print(code); Serial.print(F(": ")); Serial.println(http.getString()); }
    else { Serial.print(F("[alexa] request failed: ")); Serial.println(http.errorToString(code)); }
    http.end();
  } else Serial.println(F("[alexa] http.begin() failed"));
  wifiOff();
}
