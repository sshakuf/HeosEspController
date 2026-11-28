#ifndef BRINGUP_SCREEN
#include "ui.h"

#include <Arduino.h>

#include "board.h"
#include "env_config.h"
#include "geometry.h"
#include "ota.h"
#include "receiver.h"

// Colours from the design.
static const uint32_t COLOR_ZONE[2] = {0xffb020, 0x2fd3c8};
static const uint32_t COLOR_OFF = 0x555555;
static const uint32_t COLOR_BUTTON = 0x222222;
static const uint32_t COLOR_SPOTIFY = 0x1DB954;

static const int ARC_WIDTH = 22;
static const int HALF_CENTRE_OFFSET = 108;  // each half's text sits this far from the centre line
static const uint32_t TAP_MAX_MS = 500;
// Plugged in: dim after 30 s, screen off after 2 min, everything stays connected.
static const uint32_t DIM_AFTER_MS = 30000, OFF_AFTER_MS = 120000;
// On battery: dim after 20 s, deep sleep after 60 s (a touch wakes it; ready again in a few seconds).
static const uint32_t BATTERY_DIM_AFTER_MS = 20000, BATTERY_SLEEP_AFTER_MS = 60000;
static const uint8_t BRIGHT_FULL = 200, BRIGHT_DIM = 40, BRIGHT_OFF = 0;
static const uint32_t HOLD_DRAG_VALUE_MS = 3000;  // how long a released drag value waits for confirmation

struct ZoneWidgets {
  lv_obj_t* arc;
  lv_obj_t* name;
  lv_obj_t* value;
};

static lv_obj_t* mainScreen;
static lv_obj_t* spotifyScreen;
static ZoneWidgets zoneUi[2];
static lv_obj_t* playButton;
static lv_obj_t* playIcon;
static lv_obj_t* nextIcon;
static lv_obj_t* batteryLabel;
static lv_obj_t* titleLabel;
static lv_font_t textFont;  // Montserrat 20 with a Hebrew fallback

static lv_obj_t* overlay;
static lv_obj_t* overlayText;
static lv_obj_t* overlayDots;
static lv_obj_t* noticeLabel;  // small warning line on the main screen  // animated, so a slow connection does not look frozen

static uint32_t seenGeneration = 0xFFFFFFFF;
static Model shown;  // the model the screen was last drawn from

// Touch state.
static Hit pressHit = Hit::None;
static uint32_t pressMs = 0;
static bool dragging = false;
static Zone dragZone = Zone::Main;
static uint8_t dragLevel = 0;
static bool swallowPress = false;  // the touch that woke the screen does nothing else
// After a drag ends, keep showing its value until the receiver confirms it (or 3 s pass).
static bool holding[2] = {false, false};
static uint8_t holdLevel[2] = {0, 0};
static uint32_t holdUntil[2] = {0, 0};

enum class Backlight : uint8_t { Full, Dim, Off };
static Backlight backlight = Backlight::Full;

const lv_font_t* uiTextFont() { return &textFont; }

static void setBacklight(Backlight b) {
  if (b == backlight) return;
  backlight = b;
  boardSetBrightness(b == Backlight::Full ? BRIGHT_FULL : b == Backlight::Dim ? BRIGHT_DIM : BRIGHT_OFF);
}

static lv_obj_t* makeLabel(lv_obj_t* parent, const lv_font_t* font, int xOffset, int yOffset) {
  lv_obj_t* l = lv_label_create(parent);
  lv_obj_set_style_text_font(l, font, 0);
  lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_align(l, LV_ALIGN_CENTER, xOffset, yOffset);
  return l;
}

static lv_obj_t* makeDisc(lv_obj_t* parent, int cx, int cy, int radius, uint32_t color) {
  lv_obj_t* d = lv_obj_create(parent);
  lv_obj_set_size(d, radius * 2, radius * 2);
  lv_obj_set_pos(d, cx - radius, cy - radius);
  lv_obj_set_style_radius(d, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_style_bg_color(d, lv_color_hex(color), 0);
  lv_obj_set_style_border_width(d, 0, 0);
  lv_obj_set_style_pad_all(d, 0, 0);
  lv_obj_clear_flag(d, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
  return d;
}

// LVGL measures angles clockwise from 3 o'clock. Our arcs run 25..155 degrees
// up from the bottom on each side: Main on the left fills clockwise, Zone 2
// on the right fills anticlockwise (reverse mode).
static lv_obj_t* makeArc(lv_obj_t* parent, Zone z) {
  lv_obj_t* arc = lv_arc_create(parent);
  lv_obj_set_size(arc, SCREEN_SIZE, SCREEN_SIZE);
  lv_obj_center(arc);
  lv_obj_remove_style(arc, NULL, LV_PART_KNOB);
  lv_obj_clear_flag(arc, LV_OBJ_FLAG_CLICKABLE);
  if (z == Zone::Main) {
    lv_arc_set_bg_angles(arc, 90 + ARC_START_DEG, 90 + ARC_END_DEG);
  } else {
    lv_arc_set_bg_angles(arc, 360 + 90 - ARC_END_DEG, 90 - ARC_START_DEG);
    lv_arc_set_mode(arc, LV_ARC_MODE_REVERSE);
  }
  uint32_t color = COLOR_ZONE[static_cast<int>(z)];
  lv_obj_set_style_arc_width(arc, ARC_WIDTH, LV_PART_MAIN);
  lv_obj_set_style_arc_width(arc, ARC_WIDTH, LV_PART_INDICATOR);
  lv_obj_set_style_arc_color(arc, lv_color_mix(lv_color_hex(color), lv_color_black(), 40), LV_PART_MAIN);
  lv_obj_set_style_arc_color(arc, lv_color_hex(color), LV_PART_INDICATOR);
  return arc;
}

// What is currently on screen. Styles and texts are only touched when they
// actually change: every style call invalidates its whole object, and the arcs
// are screen-sized, so redrawing blindly repaints all 466x466 pixels (~115 ms).
enum class ZoneLook : int8_t { Unset = -1, Unknown, Off, On, OnMuted };
static ZoneLook lookShown[2] = {ZoneLook::Unset, ZoneLook::Unset};
static int levelShown[2] = {-1, -1};
static int rangeShown[2] = {-1, -1};
static int playShown = -1;     // PlayState, or -1
static int canPlayShown = -1;  // bool, or -1
static int linkShown = -1;     // Link, or -1

static void drawZone(Zone z, const Model& m) {
  int i = static_cast<int>(z);
  const ZoneState& s = m.zone[i];
  ZoneWidgets& w = zoneUi[i];
  int limit = volumeLimit(m, VOLUME_CAP);
  if (limit < 1) limit = 1;

  ZoneLook look = !s.known ? ZoneLook::Unknown : !s.on ? ZoneLook::Off : s.muted ? ZoneLook::OnMuted : ZoneLook::On;
  bool on = look == ZoneLook::On || look == ZoneLook::OnMuted;

  if (look != lookShown[i]) {
    lookShown[i] = look;
    levelShown[i] = -1;  // the value label's text must be rewritten
    if (on) {
      lv_obj_set_style_text_color(w.name, lv_color_hex(COLOR_ZONE[i]), 0);
      lv_obj_set_style_text_color(w.value, look == ZoneLook::OnMuted ? lv_color_hex(0x888888) : lv_color_white(), 0);
      lv_obj_set_style_text_font(w.value, &lv_font_montserrat_48, 0);
      lv_obj_set_style_arc_opa(w.arc, LV_OPA_COVER, LV_PART_INDICATOR);
      lv_obj_set_style_arc_opa(w.arc, LV_OPA_COVER, LV_PART_MAIN);
    } else {
      lv_obj_set_style_text_color(w.name, lv_color_hex(COLOR_OFF), 0);
      lv_obj_set_style_text_color(w.value, lv_color_hex(COLOR_OFF), 0);
      lv_obj_set_style_text_font(w.value, &lv_font_montserrat_28, 0);
      lv_label_set_text(w.value, look == ZoneLook::Off ? "OFF" : "--");
      lv_obj_set_style_arc_opa(w.arc, LV_OPA_TRANSP, LV_PART_INDICATOR);
      lv_obj_set_style_arc_opa(w.arc, LV_OPA_50, LV_PART_MAIN);
    }
  }
  if (!on) return;

  int level = s.volume;
  if (dragging && dragZone == z) {
    level = dragLevel;
  } else if (holding[i]) {
    level = holdLevel[i];
  }
  if (limit != rangeShown[i]) {
    rangeShown[i] = limit;
    lv_arc_set_range(w.arc, 0, limit);
    levelShown[i] = -1;
  }
  if (level != levelShown[i]) {
    levelShown[i] = level;
    lv_label_set_text_fmt(w.value, "%d", level);
    // The arc cannot show more than its length even if the receiver is louder than the cap.
    lv_arc_set_value(w.arc, level > limit ? limit : level);
  }
}

static void drawAll() {
  Model m = receiverSnapshot();
  Link link = receiverLink();
  shown = m;

  // A drag stops the moment its zone is reported off.
  if (dragging && !(m.zone[static_cast<int>(dragZone)].known && m.zone[static_cast<int>(dragZone)].on)) {
    dragging = false;
  }
  for (int i = 0; i < 2; ++i) {
    if (holding[i] && (m.zone[i].volume == holdLevel[i] || !m.zone[i].on)) holding[i] = false;
  }
  if (link != Link::Ready) dragging = false;

  drawZone(Zone::Main, m);
  drawZone(Zone::Zone2, m);

  static char titleShown[sizeof(m.title)] = "\x01";  // impossible value: forces the first draw
  if (strcmp(titleShown, m.title) != 0) {
    strlcpy(titleShown, m.title, sizeof(titleShown));
    lv_label_set_text(titleLabel, m.title);
  }

  int canPlay = m.heosLink && m.play != PlayState::Unknown;
  if (static_cast<int>(m.play) != playShown) {
    playShown = static_cast<int>(m.play);
    lv_label_set_text(playIcon, m.play == PlayState::Playing ? LV_SYMBOL_PAUSE : LV_SYMBOL_PLAY);
  }
  if (canPlay != canPlayShown) {
    canPlayShown = canPlay;
    lv_obj_set_style_text_color(playIcon, canPlay ? lv_color_white() : lv_color_hex(COLOR_OFF), 0);
    lv_obj_set_style_text_color(nextIcon, canPlay ? lv_color_white() : lv_color_hex(COLOR_OFF), 0);
  }

  if (static_cast<int>(link) != linkShown) {
    linkShown = static_cast<int>(link);
    // A receiver that is connected but silent still plays and pauses over HEOS,
    // so the main screen stays usable with a warning instead of being covered.
    lv_label_set_text(noticeLabel, link == Link::NotAnswering ? "receiver not answering - restart it" : "");
    if (link == Link::Ready || link == Link::NotAnswering) {
      lv_obj_add_flag(overlay, LV_OBJ_FLAG_HIDDEN);
    } else {
      switch (link) {
        case Link::NoWifi: lv_label_set_text_fmt(overlayText, "Connecting to\n%s", WIFI_SSID); break;
        case Link::Searching: lv_label_set_text(overlayText, "Looking for\nreceiver"); break;
        default: lv_label_set_text(overlayText, "Connecting"); break;
      }
      lv_obj_clear_flag(overlay, LV_OBJ_FLAG_HIDDEN);
    }
  }
}

// Battery, top centre: icon and percentage. Hidden when running from USB with no battery.
static void drawBattery() {
  static int shownPct = -2;
  static int shownCharging = -1;
  int pct = boardBatteryPercent();
  int charging = boardBatteryCharging();
  if (pct == shownPct && charging == shownCharging) return;
  shownPct = pct;
  shownCharging = charging;
  if (pct < 0) {
    lv_label_set_text(batteryLabel, "");
    return;
  }
  const char* icon = charging ? LV_SYMBOL_CHARGE
                     : pct >= 88 ? LV_SYMBOL_BATTERY_FULL
                     : pct >= 63 ? LV_SYMBOL_BATTERY_3
                     : pct >= 38 ? LV_SYMBOL_BATTERY_2
                     : pct >= 13 ? LV_SYMBOL_BATTERY_1
                                 : LV_SYMBOL_BATTERY_EMPTY;
  lv_obj_set_style_text_color(batteryLabel, lv_color_hex(pct < 13 && !charging ? 0xff5040 : 0xaaaaaa), 0);
  lv_label_set_text_fmt(batteryLabel, "%s %d%%", icon, pct);
}

static void showMain() { lv_scr_load(mainScreen); }

static bool zoneIsOn(Zone z) {
  const ZoneState& s = shown.zone[static_cast<int>(z)];
  return s.known && s.on;
}

static void sendDragLevel(const lv_point_t& p) {
  uint8_t level = arcLevel(dragZone, p.x, p.y, volumeLimit(shown, VOLUME_CAP));
  if (level == dragLevel) return;
  dragLevel = level;
  receiverSend(Command{Command::SetVolume, dragZone, false, level});
  drawZone(dragZone, shown);
}

static void onTouch(lv_event_t* e) {
  lv_event_code_t code = lv_event_get_code(e);
  lv_indev_t* indev = lv_indev_get_act();
  if (!indev) return;
  lv_point_t p;
  lv_indev_get_point(indev, &p);

  if (code == LV_EVENT_PRESSED) {
    swallowPress = (backlight == Backlight::Off);
    setBacklight(Backlight::Full);
    pressHit = swallowPress ? Hit::None : hitTest(p.x, p.y);
    pressMs = millis();
    dragging = false;
    Link link = receiverLink();
    if (link != Link::Ready && link != Link::NotAnswering) pressHit = Hit::None;
    if (pressHit == Hit::MainArc || pressHit == Hit::Zone2Arc) {
      Zone z = pressHit == Hit::MainArc ? Zone::Main : Zone::Zone2;
      if (zoneIsOn(z)) {  // an off zone's arc does nothing
        dragging = true;
        dragZone = z;
        dragLevel = 255;  // force the first value out
        holding[static_cast<int>(z)] = false;
        sendDragLevel(p);
      }
    }
    return;
  }

  if (code == LV_EVENT_PRESSING) {
    if (dragging) sendDragLevel(p);
    return;
  }

  // RELEASED or PRESS_LOST
  if (dragging) {
    dragging = false;
    int i = static_cast<int>(dragZone);
    receiverSend(Command{Command::DragEnd, dragZone, false, 0});
    holding[i] = true;
    holdLevel[i] = dragLevel;
    holdUntil[i] = millis() + HOLD_DRAG_VALUE_MS;
    drawZone(dragZone, shown);
    return;
  }
  if (code != LV_EVENT_RELEASED || swallowPress) return;
  if (millis() - pressMs > TAP_MAX_MS) return;
  if (hitTest(p.x, p.y) != pressHit) return;  // slid off what was pressed

  switch (pressHit) {
    case Hit::MainHalf:
    case Hit::Zone2Half: {
      Zone z = pressHit == Hit::MainHalf ? Zone::Main : Zone::Zone2;
      const ZoneState& s = shown.zone[static_cast<int>(z)];
      // The half redraws only when the receiver reports the change.
      if (s.known) receiverSend(Command{Command::SetPower, z, !s.on, 0});
      break;
    }
    case Hit::PlayPause:
      receiverSend(Command{Command::TogglePlay, Zone::Main, false, 0});
      break;
    case Hit::Next:
      receiverSend(Command{Command::NextTrack, Zone::Main, false, 0});
      break;
    case Hit::Spotify:
      lv_scr_load(spotifyScreen);
      uiSpotifyShown();
      break;
    default:
      break;
  }
}

void uiBegin() {
  textFont = lv_font_montserrat_20;
  textFont.fallback = &lv_font_dejavu_16_persian_hebrew;

  mainScreen = lv_scr_act();
  lv_obj_set_style_bg_color(mainScreen, lv_color_black(), 0);
  lv_obj_clear_flag(mainScreen, LV_OBJ_FLAG_SCROLLABLE);

  static const char* NAMES[2] = {ZONE1_NAME, ZONE2_NAME};
  for (int i = 0; i < 2; ++i) {
    Zone z = static_cast<Zone>(i);
    int x = (i == 0 ? -1 : 1) * HALF_CENTRE_OFFSET;
    zoneUi[i].arc = makeArc(mainScreen, z);
    zoneUi[i].name = makeLabel(mainScreen, &lv_font_montserrat_20, x, -52);
    lv_label_set_text(zoneUi[i].name, NAMES[i]);
    zoneUi[i].value = makeLabel(mainScreen, &lv_font_montserrat_48, x, 0);
    lv_label_set_text(zoneUi[i].value, "--");
  }

  playButton = makeDisc(mainScreen, PLAY_X, PLAY_Y, PLAY_RADIUS, COLOR_BUTTON);
  playIcon = lv_label_create(playButton);
  lv_obj_set_style_text_font(playIcon, &lv_font_montserrat_28, 0);
  lv_label_set_text(playIcon, LV_SYMBOL_PLAY);
  lv_obj_center(playIcon);

  noticeLabel = makeLabel(mainScreen, &lv_font_montserrat_14, 0, -152);
  lv_obj_set_style_text_color(noticeLabel, lv_color_hex(0xff5040), 0);
  lv_label_set_text(noticeLabel, "");

  batteryLabel = makeLabel(mainScreen, &lv_font_montserrat_20, 0, -180);
  lv_label_set_text(batteryLabel, "");

  // Song title between play/pause and the Spotify button; scrolls sideways when too long.
  titleLabel = lv_label_create(mainScreen);
  lv_obj_set_style_text_font(titleLabel, uiTextFont(), 0);
  lv_obj_set_style_text_color(titleLabel, lv_color_hex(0xbbbbbb), 0);
  lv_obj_set_style_text_align(titleLabel, LV_TEXT_ALIGN_CENTER, 0);
  lv_label_set_long_mode(titleLabel, LV_LABEL_LONG_SCROLL_CIRCULAR);
  lv_obj_set_width(titleLabel, 250);
  lv_obj_set_style_anim_speed(titleLabel, 30, 0);
  lv_label_set_text(titleLabel, "");
  lv_obj_align(titleLabel, LV_ALIGN_CENTER, 0, 72);

  lv_obj_t* next = makeDisc(mainScreen, NEXT_X, NEXT_Y, NEXT_RADIUS, COLOR_BUTTON);
  nextIcon = lv_label_create(next);
  lv_obj_set_style_text_font(nextIcon, &lv_font_montserrat_28, 0);
  lv_label_set_text(nextIcon, LV_SYMBOL_NEXT);
  lv_obj_center(nextIcon);

  lv_obj_t* spotify = makeDisc(mainScreen, SPOTIFY_X, SPOTIFY_Y, SPOTIFY_RADIUS, COLOR_SPOTIFY);
  lv_obj_t* spotifyIcon = lv_label_create(spotify);
  lv_obj_set_style_text_font(spotifyIcon, &lv_font_montserrat_28, 0);
  lv_obj_set_style_text_color(spotifyIcon, lv_color_black(), 0);
  lv_label_set_text(spotifyIcon, LV_SYMBOL_AUDIO);
  lv_obj_center(spotifyIcon);

  // One transparent layer takes every touch and routes it by position.
  lv_obj_t* touchLayer = lv_obj_create(mainScreen);
  lv_obj_set_size(touchLayer, SCREEN_SIZE, SCREEN_SIZE);
  lv_obj_set_pos(touchLayer, 0, 0);
  lv_obj_set_style_bg_opa(touchLayer, LV_OPA_TRANSP, 0);
  lv_obj_set_style_border_width(touchLayer, 0, 0);
  lv_obj_clear_flag(touchLayer, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_add_flag(touchLayer, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(touchLayer, onTouch, LV_EVENT_PRESSED, NULL);
  lv_obj_add_event_cb(touchLayer, onTouch, LV_EVENT_PRESSING, NULL);
  lv_obj_add_event_cb(touchLayer, onTouch, LV_EVENT_RELEASED, NULL);
  lv_obj_add_event_cb(touchLayer, onTouch, LV_EVENT_PRESS_LOST, NULL);

  // Status overlay, drawn over everything but under the touch layer's events
  // (touches are ignored while the link is down).
  overlay = lv_obj_create(mainScreen);
  lv_obj_set_size(overlay, SCREEN_SIZE, SCREEN_SIZE);
  lv_obj_set_pos(overlay, 0, 0);
  lv_obj_set_style_bg_color(overlay, lv_color_black(), 0);
  lv_obj_set_style_bg_opa(overlay, LV_OPA_COVER, 0);
  lv_obj_set_style_border_width(overlay, 0, 0);
  lv_obj_clear_flag(overlay, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
  overlayText = makeLabel(overlay, &lv_font_montserrat_28, 0, -20);
  lv_obj_set_style_text_color(overlayText, lv_color_white(), 0);
  overlayDots = makeLabel(overlay, &lv_font_montserrat_48, 0, 50);
  lv_obj_set_style_text_color(overlayDots, lv_color_hex(COLOR_ZONE[0]), 0);
  lv_label_set_text(overlayDots, "");
  lv_obj_move_foreground(touchLayer);

  spotifyScreen = uiSpotifyCreate(showMain);

  boardSetBrightness(BRIGHT_FULL);
  // The touch that woke the remote from sleep must not also press something.
  if (boardWokeFromSleep()) lv_indev_wait_release(lv_indev_get_next(NULL));
  drawAll();
}

void uiShowUpdate(int percent) {
  static lv_obj_t* box = nullptr;
  static lv_obj_t* text = nullptr;
  if (!box) {
    box = lv_obj_create(lv_layer_top());  // above every screen
    lv_obj_set_size(box, SCREEN_SIZE, SCREEN_SIZE);
    lv_obj_set_pos(box, 0, 0);
    lv_obj_set_style_bg_color(box, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(box, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(box, 0, 0);
    lv_obj_set_style_radius(box, 0, 0);
    lv_obj_clear_flag(box, LV_OBJ_FLAG_SCROLLABLE);
    text = makeLabel(box, &lv_font_montserrat_28, 0, 0);
    lv_obj_set_style_text_color(text, lv_color_white(), 0);
  }
  boardSetBrightness(BRIGHT_FULL);
  if (percent < 0) {
    lv_label_set_text(text, "Update failed");
  } else if (percent >= 100) {
    lv_label_set_text(text, "Updated.\nRestarting");
    receiverShutdown();  // hang up properly before the restart
  } else {
    lv_label_set_text_fmt(text, "Updating\n%d%%", percent);
  }
  lv_refr_now(NULL);
  if (percent < 0) {  // leave the message up briefly, then carry on as before
    delay(2000);
    lv_obj_del(box);
    box = text = nullptr;
  }
}

void uiLoop() {
  uint32_t now = millis();
  bool redraw = false;
  bool onMain = lv_scr_act() == mainScreen;

  if (!onMain) {
    // Pages other than the main screen have ordinary buttons, so waking is
    // handled here: the touch that wakes a dark screen is swallowed whole.
    if (backlight == Backlight::Off && boardIdleMs() < 500) {
      setBacklight(Backlight::Full);
      lv_indev_wait_release(lv_indev_get_next(NULL));
    }
    uiSpotifyLoop();
  }

  uint32_t gen = receiverGeneration();
  if (gen != seenGeneration) {
    seenGeneration = gen;
    redraw = true;
  }
  for (int i = 0; i < 2; ++i) {
    if (holding[i] && static_cast<int32_t>(now - holdUntil[i]) >= 0) {
      holding[i] = false;  // never confirmed: snap back to what the receiver says
      redraw = true;
    }
  }
  if (redraw) drawAll();

  // Dots marching on the status screen while anything is still connecting.
  static uint32_t lastDot = 0;
  static uint8_t dotStep = 0;
  Link linkNow = receiverLink();
  if (linkNow != Link::Ready && linkNow != Link::NotAnswering && now - lastDot >= 350) {
    static const char* const DOTS[] = {".", ". .", ". . .", ""};
    lastDot = now;
    dotStep = (dotStep + 1) % 4;
    lv_label_set_text(overlayDots, DOTS[dotStep]);
  }

  static uint32_t lastBattery = 0;
  if (lastBattery == 0 || now - lastBattery >= 10000) {
    lastBattery = now ? now : 1;
    drawBattery();
  }

  static bool onUsb = true;
  static uint32_t lastPowerCheck = 0;
  if (lastPowerCheck == 0 || now - lastPowerCheck >= 2000) {
    lastPowerCheck = now ? now : 1;
    onUsb = boardOnUsbPower();
  }

  // PWR or BOOT button: close the screen, or open it again.
  if (boardButtonPressed()) {
    if (backlight == Backlight::Off) {
      boardPokeIdle();
      setBacklight(Backlight::Full);
    } else if (onUsb) {
      if (!onMain) showMain();
      setBacklight(Backlight::Off);  // stays connected; a touch or the button opens it
      return;
    } else if (!otaActive()) {
      receiverShutdown();
      boardDeepSleep();  // on battery, closed means asleep; does not return
    }
  }

  uint32_t idle = boardIdleMs();
  if (!onUsb) {
    if (idle >= BATTERY_SLEEP_AFTER_MS && !dragging && !otaActive()) {
      receiverShutdown();  // hang up properly first
      boardDeepSleep();    // does not return
    }
    if (idle >= BATTERY_DIM_AFTER_MS) {
      if (backlight == Backlight::Full) setBacklight(Backlight::Dim);
    } else if (backlight != Backlight::Full) {
      setBacklight(Backlight::Full);
    }
    return;
  }
  if (idle >= OFF_AFTER_MS) {
    if (backlight != Backlight::Off && !onMain) showMain();  // wake up on the main screen
    setBacklight(Backlight::Off);
  } else if (idle >= DIM_AFTER_MS) {
    if (backlight == Backlight::Full) setBacklight(Backlight::Dim);
  } else if (backlight == Backlight::Dim) {
    setBacklight(Backlight::Full);
  }
}
#endif  // BRINGUP_SCREEN
