#ifndef BRINGUP_SCREEN
#include <Arduino.h>

#include "spotify.h"
#include "ui.h"

// The Spotify page: your playlists, recently played first. Tap one to play it
// on the receiver; the round button on the left edge goes back.

static void (*backCb)() = nullptr;
static lv_obj_t* screen;
static lv_obj_t* listBox;
static lv_obj_t* status;
static lv_obj_t* header;  // the "Spotify" title; hidden once the list is scrolled
static uint32_t seenGeneration = 0xFFFFFFFF;

// The title is only there at the top of the list; scrolling gives its space to the rows.
static void onScroll(lv_event_t*) {
  bool atTop = lv_obj_get_scroll_y(listBox) < 12;
  if (atTop) {
    lv_obj_clear_flag(header, LV_OBJ_FLAG_HIDDEN);
  } else {
    lv_obj_add_flag(header, LV_OBJ_FLAG_HIDDEN);
  }
}

static void onBack(lv_event_t*) {
  if (backCb) backCb();
}

// Tapping a playlist asks first: Play or Cancel. Nothing changes until Play.
static lv_obj_t* confirmBox;
static lv_obj_t* confirmName;
static size_t confirmIndex = 0;

static void onRow(lv_event_t* e) {
  confirmIndex = reinterpret_cast<size_t>(lv_event_get_user_data(e));
  char name[64];
  if (!spotifyName(confirmIndex, name, sizeof(name))) return;
  lv_label_set_text(confirmName, name);
  lv_obj_clear_flag(confirmBox, LV_OBJ_FLAG_HIDDEN);
}

static void onConfirmPlay(lv_event_t*) {
  lv_obj_add_flag(confirmBox, LV_OBJ_FLAG_HIDDEN);
  spotifyPlay(confirmIndex);
}

static void onConfirmCancel(lv_event_t*) { lv_obj_add_flag(confirmBox, LV_OBJ_FLAG_HIDDEN); }

static void showStatus(const char* text) {
  lv_label_set_text(status, text);
  lv_obj_clear_flag(status, LV_OBJ_FLAG_HIDDEN);
  lv_obj_add_flag(listBox, LV_OBJ_FLAG_HIDDEN);
}

static void buildList() {
  lv_obj_clean(listBox);
  size_t n = spotifyCount();
  char name[64];
  for (size_t i = 0; i < n; ++i) {
    if (!spotifyName(i, name, sizeof(name))) break;
    lv_obj_t* row = lv_btn_create(listBox);
    lv_obj_set_size(row, 290, 58);
    lv_obj_set_style_radius(row, 29, 0);
    lv_obj_set_style_bg_color(row, lv_color_hex(0x1a1a1a), 0);
    lv_obj_set_style_bg_color(row, lv_color_hex(0x1DB954), LV_STATE_PRESSED);
    lv_obj_set_style_shadow_width(row, 0, 0);
    lv_obj_add_event_cb(row, onRow, LV_EVENT_CLICKED, reinterpret_cast<void*>(i));

    lv_obj_t* label = lv_label_create(row);
    lv_obj_set_style_text_font(label, uiTextFont(), 0);
    lv_obj_set_style_text_color(label, lv_color_white(), 0);
    lv_label_set_long_mode(label, LV_LABEL_LONG_DOT);
    lv_obj_set_width(label, 250);
    lv_obj_set_style_text_align(label, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_text(label, name);
    lv_obj_center(label);
  }
  lv_obj_scroll_to_y(listBox, 0, LV_ANIM_OFF);
  lv_obj_clear_flag(header, LV_OBJ_FLAG_HIDDEN);
}

lv_obj_t* uiSpotifyCreate(void (*onBackCb)()) {
  backCb = onBackCb;

  screen = lv_obj_create(NULL);
  lv_obj_set_style_bg_color(screen, lv_color_black(), 0);
  lv_obj_clear_flag(screen, LV_OBJ_FLAG_SCROLLABLE);

  // The list scrolls under the round screen's top and bottom; the padding lets
  // the first and last rows reach the wide middle of the circle.
  listBox = lv_obj_create(screen);
  lv_obj_set_size(listBox, 310, 466);
  lv_obj_set_pos(listBox, 104, 0);  // the left edge is kept clear for the back button
  lv_obj_set_style_bg_opa(listBox, LV_OPA_TRANSP, 0);
  lv_obj_set_style_border_width(listBox, 0, 0);
  lv_obj_set_style_pad_top(listBox, 120, 0);
  lv_obj_set_style_pad_bottom(listBox, 150, 0);
  lv_obj_set_style_pad_left(listBox, 0, 0);
  lv_obj_set_style_pad_right(listBox, 0, 0);
  lv_obj_add_event_cb(listBox, onScroll, LV_EVENT_SCROLL, NULL);
  lv_obj_set_style_pad_row(listBox, 10, 0);
  lv_obj_set_flex_flow(listBox, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_flex_align(listBox, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_scroll_dir(listBox, LV_DIR_VER);
  lv_obj_set_scrollbar_mode(listBox, LV_SCROLLBAR_MODE_OFF);

  status = lv_label_create(screen);
  lv_obj_set_style_text_font(status, &lv_font_montserrat_20, 0);
  lv_obj_set_style_text_color(status, lv_color_hex(0xaaaaaa), 0);
  lv_obj_set_style_text_align(status, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_set_width(status, 300);
  lv_label_set_text(status, "");
  lv_obj_center(status);

  // Title, on a black cap so the first rows slide underneath it.
  header = lv_obj_create(screen);
  lv_obj_set_size(header, 466, 96);
  lv_obj_set_pos(header, 0, 0);
  lv_obj_set_style_bg_color(header, lv_color_black(), 0);
  lv_obj_set_style_border_width(header, 0, 0);
  lv_obj_set_style_radius(header, 0, 0);
  lv_obj_clear_flag(header, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
  lv_obj_t* title = lv_label_create(header);
  lv_obj_set_style_text_font(title, &lv_font_montserrat_28, 0);
  lv_obj_set_style_text_color(title, lv_color_hex(0x1DB954), 0);
  lv_label_set_text(title, "Spotify");
  lv_obj_align(title, LV_ALIGN_BOTTOM_MID, 0, 6);

  // Back: on the left edge at mid height, beside the list rather than over it.
  lv_obj_t* back = lv_btn_create(screen);
  lv_obj_set_size(back, 72, 72);
  lv_obj_set_pos(back, 16, 233 - 36);
  lv_obj_set_style_radius(back, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_style_bg_color(back, lv_color_hex(0x222222), 0);
  lv_obj_set_style_shadow_width(back, 0, 0);
  lv_obj_add_event_cb(back, onBack, LV_EVENT_CLICKED, NULL);
  lv_obj_t* arrow = lv_label_create(back);
  lv_obj_set_style_text_font(arrow, &lv_font_montserrat_28, 0);
  lv_obj_set_style_text_color(arrow, lv_color_white(), 0);
  lv_label_set_text(arrow, LV_SYMBOL_LEFT);
  lv_obj_center(arrow);

  // Confirmation, covering the whole page.
  confirmBox = lv_obj_create(screen);
  lv_obj_set_size(confirmBox, 466, 466);
  lv_obj_set_pos(confirmBox, 0, 0);
  lv_obj_set_style_bg_color(confirmBox, lv_color_black(), 0);
  lv_obj_set_style_border_width(confirmBox, 0, 0);
  lv_obj_set_style_radius(confirmBox, 0, 0);
  lv_obj_clear_flag(confirmBox, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_add_flag(confirmBox, LV_OBJ_FLAG_HIDDEN);

  lv_obj_t* ask = lv_label_create(confirmBox);
  lv_obj_set_style_text_font(ask, &lv_font_montserrat_20, 0);
  lv_obj_set_style_text_color(ask, lv_color_hex(0x888888), 0);
  lv_label_set_text(ask, "Play this playlist?");
  lv_obj_align(ask, LV_ALIGN_CENTER, 0, -130);

  confirmName = lv_label_create(confirmBox);
  lv_obj_set_style_text_font(confirmName, uiTextFont(), 0);
  lv_obj_set_style_text_color(confirmName, lv_color_white(), 0);
  lv_obj_set_style_text_align(confirmName, LV_TEXT_ALIGN_CENTER, 0);
  lv_label_set_long_mode(confirmName, LV_LABEL_LONG_WRAP);
  lv_obj_set_width(confirmName, 320);
  lv_obj_set_style_max_height(confirmName, 80, 0);
  lv_label_set_text(confirmName, "");
  lv_obj_align(confirmName, LV_ALIGN_CENTER, 0, -70);

  lv_obj_t* yes = lv_btn_create(confirmBox);
  lv_obj_set_size(yes, 150, 70);
  lv_obj_align(yes, LV_ALIGN_CENTER, 82, 40);
  lv_obj_set_style_radius(yes, 35, 0);
  lv_obj_set_style_bg_color(yes, lv_color_hex(0x1DB954), 0);
  lv_obj_set_style_shadow_width(yes, 0, 0);
  lv_obj_add_event_cb(yes, onConfirmPlay, LV_EVENT_CLICKED, NULL);
  lv_obj_t* yesText = lv_label_create(yes);
  lv_obj_set_style_text_font(yesText, &lv_font_montserrat_20, 0);
  lv_obj_set_style_text_color(yesText, lv_color_black(), 0);
  lv_label_set_text(yesText, LV_SYMBOL_PLAY " Play");
  lv_obj_center(yesText);

  lv_obj_t* no = lv_btn_create(confirmBox);
  lv_obj_set_size(no, 150, 70);
  lv_obj_align(no, LV_ALIGN_CENTER, -82, 40);
  lv_obj_set_style_radius(no, 35, 0);
  lv_obj_set_style_bg_color(no, lv_color_hex(0x2a2a2a), 0);
  lv_obj_set_style_shadow_width(no, 0, 0);
  lv_obj_add_event_cb(no, onConfirmCancel, LV_EVENT_CLICKED, NULL);
  lv_obj_t* noText = lv_label_create(no);
  lv_obj_set_style_text_font(noText, &lv_font_montserrat_20, 0);
  lv_obj_set_style_text_color(noText, lv_color_white(), 0);
  lv_label_set_text(noText, "Cancel");
  lv_obj_center(noText);

  return screen;
}

static uint32_t builtVersion = 0xFFFFFFFF;
static uint32_t statusUntil = 0;  // a failure message gives way to the list again after a moment

static void showList() {
  if (spotifyListVersion() != builtVersion) {
    builtVersion = spotifyListVersion();
    buildList();
  }
  lv_obj_add_flag(status, LV_OBJ_FLAG_HIDDEN);
  lv_obj_clear_flag(listBox, LV_OBJ_FLAG_HIDDEN);
}

void uiSpotifyShown() {
  lv_obj_add_flag(confirmBox, LV_OBJ_FLAG_HIDDEN);
  seenGeneration = 0xFFFFFFFF;  // redraw from the current state
  statusUntil = 0;
  spotifyAcknowledge();         // a finished play or an old error is not news any more
  spotifyLoadPlaylists();       // refresh in the background; the saved list is shown meanwhile
}

void uiSpotifyLoop() {
  uint32_t now = millis();
  bool haveList = spotifyCount() > 0;

  if (statusUntil && static_cast<int32_t>(now - statusUntil) >= 0) {
    statusUntil = 0;
    spotifyAcknowledge();
    if (haveList) showList();
  }
  // A background refresh finished with changes while the list is on screen.
  // Not while the Play/Cancel question is up: its playlist must not move underneath it.
  if (haveList && !statusUntil && spotifyListVersion() != builtVersion &&
      lv_obj_has_flag(confirmBox, LV_OBJ_FLAG_HIDDEN) && spotifyState() == SpotifyState::Ready) {
    showList();
  }

  uint32_t gen = spotifyGeneration();
  if (gen == seenGeneration) return;
  seenGeneration = gen;

  switch (spotifyState()) {
    case SpotifyState::NotConfigured:
      showStatus(spotifyMessage());
      break;
    case SpotifyState::Failed:
      showStatus(spotifyMessage());
      if (haveList) statusUntil = (now + 3000) ? (now + 3000) : 1;
      break;
    case SpotifyState::Idle:
    case SpotifyState::Loading:
      if (haveList) {
        showList();
      } else {
        showStatus("Loading playlists...");
      }
      break;
    case SpotifyState::Starting:
      showStatus("Starting...");
      break;
    case SpotifyState::Started:
      spotifyAcknowledge();
      if (backCb) backCb();
      break;
    case SpotifyState::Ready:
      if (lv_obj_has_flag(confirmBox, LV_OBJ_FLAG_HIDDEN)) showList();
      break;
  }
}
#endif  // BRINGUP_SCREEN
