#include <Arduino.h>

#include "board.h"

#ifdef BRINGUP_SCREEN
void bringupBegin();
void bringupLoop();
#else
#include "console.h"
#include "net.h"
#include "ota.h"
#include "receiver.h"
#include "spotify.h"
#include "ui.h"
#endif

void setup() {
  Serial.begin(115200);
  Serial.setTxTimeoutMs(0);  // never let logging stall the UI when nobody is reading the port
  if (!boardInit()) {
    // No display or touch: nothing useful can run. Try again from scratch
    // rather than sitting dead until someone pulls the plug.
    Serial.println("board init FAILED, restarting");
    delay(2000);
    ESP.restart();
  }
  Serial.println("board init ok");
#ifdef BRINGUP_SCREEN
  bringupBegin();
#else
  netBegin(!boardOnUsbPower());
  receiverBegin();
  spotifyBegin();
  uiBegin();
  otaBegin(uiShowUpdate);
#endif
}

void loop() {
#ifdef BRINGUP_SCREEN
  boardLoop();
  bringupLoop();
#else
  // PERF: worst time per stage, reported once a second when anything is slow.
  static uint32_t worstLvgl = 0, worstUi = 0, worstConsole = 0, lastReport = 0;
  uint32_t t0 = millis();
  boardLoop();
  uint32_t t1 = millis();
  uiLoop();
  netLoop();
  otaLoop();
  uint32_t t2 = millis();
  consoleLoop();
  uint32_t t3 = millis();
  worstLvgl = max(worstLvgl, t1 - t0);
  worstUi = max(worstUi, t2 - t1);
  worstConsole = max(worstConsole, t3 - t2);
  if (t3 - lastReport >= 1000) {
    if (worstLvgl > 30 || worstUi > 30 || worstConsole > 30) {
      Serial.printf("perf worst ms: lvgl=%u ui=%u console=%u flushed_px=%u flushes=%u\n", worstLvgl, worstUi,
                    worstConsole, boardPerfPixels(), boardPerfFlushes());
    }
    boardPerfReset();
    worstLvgl = worstUi = worstConsole = 0;
    lastReport = t3;
  }
#endif
  delay(5);
}
