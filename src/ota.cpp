#ifndef BRINGUP_SCREEN
#include "ota.h"

#include <ArduinoOTA.h>

#include "env_config.h"
#include "net.h"

static void (*progressCb)(int) = nullptr;
static bool started = false;
static bool active = false;

void otaBegin(void (*onProgress)(int percent)) { progressCb = onProgress; }

bool otaActive() { return active; }

void otaLoop() {
  if (!OTA_PASSWORD[0]) return;  // switched off
  if (!started) {
    if (!netUp()) return;  // needs the network for its name announcement
    ArduinoOTA.setHostname("receiver-remote");
    ArduinoOTA.setPassword(OTA_PASSWORD);
    ArduinoOTA.onStart([]() {
      active = true;
      if (progressCb) progressCb(0);
    });
    ArduinoOTA.onProgress([](unsigned int done, unsigned int total) {
      static int shown = -1;
      int percent = total ? static_cast<int>(done * 100ULL / total) : 0;
      if (percent != shown) {  // redrawing the screen for every packet would slow the transfer
        shown = percent;
        if (progressCb) progressCb(percent);
      }
    });
    ArduinoOTA.onEnd([]() {
      if (progressCb) progressCb(100);  // the UI closes the receiver connections before the restart
    });
    ArduinoOTA.onError([](ota_error_t error) {
      Serial.printf("ota: failed, error %u\n", static_cast<unsigned>(error));
      active = false;
      if (progressCb) progressCb(-1);
    });
    ArduinoOTA.begin();
    started = true;
    Serial.println("ota: ready as receiver-remote.local");
  }
  ArduinoOTA.handle();
}
#endif  // BRINGUP_SCREEN
