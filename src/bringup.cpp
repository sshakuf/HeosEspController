// Bring-up screen: proves the display and touch work on the real board.
// Built only by `pio run -e bringup`.
#ifdef BRINGUP_SCREEN
#include <Arduino.h>
#include <lvgl.h>

#include "board.h"

static lv_obj_t* label;

static void onTouch(lv_event_t* e) {
  lv_indev_t* indev = lv_indev_get_act();
  if (!indev) return;
  lv_point_t p;
  lv_indev_get_point(indev, &p);
  lv_label_set_text_fmt(label, "%d, %d", p.x, p.y);
  Serial.printf("touch %d,%d\n", p.x, p.y);
}

void bringupBegin() {

  lv_obj_t* scr = lv_scr_act();
  lv_obj_set_style_bg_color(scr, lv_color_black(), 0);
  lv_obj_clear_flag(scr, LV_OBJ_FLAG_SCROLLABLE);

  lv_obj_t* arc = lv_arc_create(scr);
  lv_obj_set_size(arc, 466, 466);
  lv_obj_center(arc);
  lv_arc_set_bg_angles(arc, 0, 360);
  lv_arc_set_value(arc, 70);
  lv_obj_remove_style(arc, NULL, LV_PART_KNOB);
  lv_obj_clear_flag(arc, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_set_style_arc_color(arc, lv_color_hex(0xffb020), LV_PART_INDICATOR);
  lv_obj_set_style_arc_width(arc, 22, LV_PART_MAIN);
  lv_obj_set_style_arc_width(arc, 22, LV_PART_INDICATOR);

  label = lv_label_create(scr);
  lv_obj_set_style_text_color(label, lv_color_white(), 0);
  lv_obj_set_style_text_font(label, &lv_font_montserrat_28, 0);
  lv_label_set_text(label, "touch me");
  lv_obj_center(label);

  lv_obj_add_flag(scr, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(scr, onTouch, LV_EVENT_PRESSING, NULL);
}

void bringupLoop() {
  // Dim after 10 s without touch so the brightness command can be checked by eye.
  static bool dim = false;
  bool wantDim = boardIdleMs() > 10000;
  if (wantDim != dim) {
    dim = wantDim;
    boardSetBrightness(dim ? 40 : 200);
  }
}
#endif  // BRINGUP_SCREEN
