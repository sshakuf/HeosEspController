#include "board.h"

#define XPOWERS_CHIP_AXP2101

#include <Arduino.h>
#include <Arduino_GFX_Library.h>
#include <TouchDrvCSTXXX.hpp>
#include <Wire.h>
#include <XPowersLib.h>
#include <driver/rtc_io.h>
#include <esp_sleep.h>
#include <lvgl.h>

// Pins, from Waveshare's HARDWARE_REFERENCE.md and pin_config.h.
static const int LCD_CS = 12, LCD_SCLK = 38, LCD_D0 = 4, LCD_D1 = 5, LCD_D2 = 6, LCD_D3 = 7, LCD_RST = 39;
static const int I2C_SDA = 15, I2C_SCL = 14, TOUCH_INT = 11, TOUCH_RST = 40;
static const uint8_t TOUCH_ADDR = 0x5A;
static const uint8_t PMIC_ADDR = 0x34;
static const int BOOT_BUTTON = 0;
static const int LCD_SIZE = 466;
static const int LCD_COL_OFFSET = 6;  // the panel's visible area starts 6 columns in
static const int DRAW_BUF_LINES = 60;

static Arduino_DataBus* bus = new Arduino_ESP32QSPI(LCD_CS, LCD_SCLK, LCD_D0, LCD_D1, LCD_D2, LCD_D3);
static Arduino_CO5300* gfx = new Arduino_CO5300(bus, LCD_RST, 0, LCD_SIZE, LCD_SIZE, LCD_COL_OFFSET, 0, 0, 0);
static TouchDrvCST92xx touch;
static XPowersAXP2101 pmic;
static bool pmicOk = false;

static lv_disp_draw_buf_t drawBuf;
static lv_disp_drv_t dispDrv;
static lv_indev_drv_t indevDrv;

static volatile bool touchIrq = false;
static bool touchDown = false;
static int16_t touchX = 0, touchY = 0;
static uint32_t lastReportMs = 0;
static uint32_t lastTouchMs = 0;

static void IRAM_ATTR onTouchIrq() { touchIrq = true; }

// The CO5300 only accepts windows that start on an even pixel and have even size.
static void rounder(lv_disp_drv_t*, lv_area_t* area) {
  area->x1 &= ~1;
  area->y1 &= ~1;
  area->x2 |= 1;
  area->y2 |= 1;
}

static uint32_t perfPixels = 0, perfFlushes = 0;

static void flush(lv_disp_drv_t* drv, const lv_area_t* area, lv_color_t* px) {
  uint32_t w = area->x2 - area->x1 + 1;
  uint32_t h = area->y2 - area->y1 + 1;
  perfPixels += w * h;
  ++perfFlushes;
#if LV_COLOR_16_SWAP
  gfx->draw16bitBeRGBBitmap(area->x1, area->y1, (uint16_t*)px, w, h);
#else
  gfx->draw16bitRGBBitmap(area->x1, area->y1, (uint16_t*)px, w, h);
#endif
  lv_disp_flush_ready(drv);
}

// The controller raises its interrupt for every report while a finger is down.
// No report for a short while means the finger has lifted.
static void readTouch(lv_indev_drv_t*, lv_indev_data_t* data) {
  uint32_t now = millis();
  if (touchIrq) {
    touchIrq = false;
    int16_t x[5], y[5];
    uint8_t n = touch.getPoint(x, y, touch.getSupportTouchPoint());
    if (n > 0) {
      touchDown = true;
      touchX = constrain(x[0], 0, LCD_SIZE - 1);
      touchY = constrain(y[0], 0, LCD_SIZE - 1);
      lastReportMs = now;
      lastTouchMs = now;
    } else {
      touchDown = false;
    }
  } else if (touchDown && now - lastReportMs > 80) {
    touchDown = false;
  }
  data->point.x = touchX;
  data->point.y = touchY;
  data->state = touchDown ? LV_INDEV_STATE_PR : LV_INDEV_STATE_REL;
}

static lv_color_t* allocBuffer(size_t pixels) {
  size_t bytes = pixels * sizeof(lv_color_t);
  void* p = heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (!p) p = heap_caps_malloc(bytes, MALLOC_CAP_8BIT);
  return static_cast<lv_color_t*>(p);
}

bool boardInit() {
  bool ok = true;

  // After a wake from deep sleep these pins are still claimed for wake-up.
  rtc_gpio_deinit(static_cast<gpio_num_t>(TOUCH_INT));
  rtc_gpio_deinit(static_cast<gpio_num_t>(BOOT_BUTTON));

  Wire.begin(I2C_SDA, I2C_SCL);
  // The touch chip does not always answer after a warm restart (watchdog,
  // re-flash) unless it is reset first, so pulse its reset line and retry.
  touch.setPins(TOUCH_RST, TOUCH_INT);
  bool touchOk = false;
  for (int attempt = 0; attempt < 3 && !touchOk; ++attempt) {
    pinMode(TOUCH_RST, OUTPUT);
    digitalWrite(TOUCH_RST, LOW);
    delay(30);
    digitalWrite(TOUCH_RST, HIGH);
    delay(80);
    touchOk = touch.begin(Wire, TOUCH_ADDR, I2C_SDA, I2C_SCL);
  }
  if (touchOk) {
    touch.setMaxCoordinates(LCD_SIZE, LCD_SIZE);
    touch.setMirrorXY(true, true);
    attachInterrupt(TOUCH_INT, onTouchIrq, FALLING);
  } else {
    Serial.println("board: touch controller not found");
    ok = false;
  }

  // Power chip: only used to read the battery. Its absence is not fatal.
  pmicOk = pmic.begin(Wire, PMIC_ADDR, I2C_SDA, I2C_SCL);
  if (pmicOk) {
    // The PWR button is wired to the power chip, which records short presses.
    pmic.disableIRQ(XPOWERS_AXP2101_ALL_IRQ);
    pmic.clearIrqStatus();
    pmic.enableIRQ(XPOWERS_AXP2101_PKEY_SHORT_IRQ);
    pmic.enableBattDetection();
    pmic.enableBattVoltageMeasure();
  } else {
    Serial.println("board: power chip not found, no battery reading");
  }

  if (!gfx->begin()) {
    Serial.println("board: display not found");
    ok = false;
  }
  gfx->fillScreen(0x0000);
  gfx->setBrightness(200);

  lv_init();
  size_t pixels = LCD_SIZE * DRAW_BUF_LINES;
  lv_color_t* a = allocBuffer(pixels);
  lv_color_t* b = allocBuffer(pixels);
  if (!a || !b) {
    Serial.println("board: no memory for the draw buffers");
    return false;
  }
  lv_disp_draw_buf_init(&drawBuf, a, b, pixels);

  lv_disp_drv_init(&dispDrv);
  dispDrv.hor_res = LCD_SIZE;
  dispDrv.ver_res = LCD_SIZE;
  dispDrv.flush_cb = flush;
  dispDrv.rounder_cb = rounder;
  dispDrv.draw_buf = &drawBuf;
  lv_disp_drv_register(&dispDrv);

  lv_indev_drv_init(&indevDrv);
  indevDrv.type = LV_INDEV_TYPE_POINTER;
  indevDrv.read_cb = readTouch;
  lv_indev_drv_register(&indevDrv);

  pinMode(BOOT_BUTTON, INPUT_PULLUP);
  lastTouchMs = millis();
  return ok;
}

void boardSetBrightness(uint8_t level) { gfx->setBrightness(level); }

void boardLoop() { lv_timer_handler(); }

uint32_t boardIdleMs() { return millis() - lastTouchMs; }

uint32_t boardPerfPixels() { return perfPixels; }
uint32_t boardPerfFlushes() { return perfFlushes; }
void boardPerfReset() { perfPixels = perfFlushes = 0; }

int boardBatteryPercent() {
  if (!pmicOk || !pmic.isBatteryConnect()) return -1;
  int pct = pmic.getBatteryPercent();
  return (pct < 0 || pct > 100) ? -1 : pct;
}

bool boardBatteryCharging() { return pmicOk && pmic.isCharging(); }

bool boardOnUsbPower() { return !pmicOk || pmic.isVbusIn(); }  // unknown counts as plugged in: never sleep by mistake

void boardDeepSleep() {
  Serial.println("board: sleeping, touch the screen to wake");
  Serial.flush();
  gfx->setBrightness(0);
  gfx->displayOff();
  detachInterrupt(TOUCH_INT);

  // The touch chip stays powered and pulls its interrupt line low on a touch;
  // that, or the BOOT button, wakes the processor.
  rtc_gpio_pullup_en(static_cast<gpio_num_t>(TOUCH_INT));
  rtc_gpio_pulldown_dis(static_cast<gpio_num_t>(TOUCH_INT));
  rtc_gpio_pullup_en(static_cast<gpio_num_t>(BOOT_BUTTON));
  rtc_gpio_pulldown_dis(static_cast<gpio_num_t>(BOOT_BUTTON));
  esp_sleep_enable_ext1_wakeup((1ULL << TOUCH_INT) | (1ULL << BOOT_BUTTON), ESP_EXT1_WAKEUP_ANY_LOW);
  esp_deep_sleep_start();
}

bool boardWokeFromSleep() { return esp_sleep_get_wakeup_cause() == ESP_SLEEP_WAKEUP_EXT1; }

bool boardButtonPressed() {
  static uint32_t lastPoll = 0;
  static bool bootWasDown = false;
  static uint32_t ignoreUntil = 0;
  uint32_t now = millis();
  if (now - lastPoll < 60) return false;  // also debounces the BOOT button
  lastPoll = now;

  bool pressed = false;
  bool bootDown = digitalRead(BOOT_BUTTON) == LOW;
  if (bootDown && !bootWasDown) pressed = true;
  bootWasDown = bootDown;

  if (pmicOk) {
    pmic.getIrqStatus();
    if (pmic.isPekeyShortPressIrq()) pressed = true;
    pmic.clearIrqStatus();
  }

  if (pressed && static_cast<int32_t>(now - ignoreUntil) < 0) return false;  // one press, one action
  if (pressed) ignoreUntil = now + 400;
  return pressed;
}

void boardPokeIdle() { lastTouchMs = millis(); }
