#include "net.h"

#include <WiFi.h>

#include "env_config.h"

void netBegin(bool powerSave) {
  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(true);
  WiFi.setSleep(powerSave);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
}

bool netUp() { return WiFi.status() == WL_CONNECTED; }

void netLoop() {
  static uint32_t downSince = 0;
  static int tries = 0;
  uint32_t now = millis();
  if (netUp()) {
    downSince = 0;
    tries = 0;
    return;
  }
  if (downSince == 0) downSince = now ? now : 1;
  if (now - downSince < 10000) return;
  downSince = now ? now : 1;
  ++tries;
  Serial.printf("net: still not connected, retry %d\n", tries);
  if (tries % 3 == 0) {  // a plain retry has not helped: power-cycle the radio
    bool powerSave = WiFi.getSleep();
    WiFi.disconnect(true);
    WiFi.mode(WIFI_OFF);
    delay(200);
    WiFi.mode(WIFI_STA);
    WiFi.setAutoReconnect(true);
    WiFi.setSleep(powerSave);
  } else {
    WiFi.disconnect();
  }
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
}
