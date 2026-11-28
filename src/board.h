#pragma once

#include <stdint.h>

// Waveshare ESP32-S3-Touch-AMOLED-1.75: display, touch and LVGL glue.
// This is the only file pair that knows pin numbers.

// Brings up the display and touch and registers them with LVGL. false if a chip did not answer.
bool boardInit();

// Panel brightness, 0 (off) to 255. The AMOLED has no backlight pin.
void boardSetBrightness(uint8_t level);

// Runs LVGL; call from loop().
void boardLoop();

// Battery charge 0-100, or -1 when no battery is connected (USB only).
int boardBatteryPercent();
bool boardBatteryCharging();

// true while USB power is plugged in (charging or just powered).
bool boardOnUsbPower();

// Powers the screen down and puts the processor into deep sleep (Wi-Fi off,
// microamps). A touch, or the BOOT button, wakes it: the firmware then starts
// again from the top, like a power-on. Does not return.
void boardDeepSleep();

// true if this start-up was a wake from boardDeepSleep().
bool boardWokeFromSleep();

// true once for each short press of the PWR button or the BOOT button.
bool boardButtonPressed();

// Counts as activity: restarts the idle timer.
void boardPokeIdle();

// Milliseconds since the screen was last touched.
uint32_t boardIdleMs();

// PERF: pixels and flush calls sent to the panel since the last reset.
uint32_t boardPerfPixels();
uint32_t boardPerfFlushes();
void boardPerfReset();
