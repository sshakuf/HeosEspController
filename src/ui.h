#pragma once

#include <lvgl.h>

// The touch UI: two halves (Main left, Zone 2 right), an arc per zone,
// play/pause in the centre and a Spotify button at the bottom.
void uiBegin();
void uiLoop();  // call from loop() after boardLoop()

// Full-screen "Updating NN%" during a firmware update over Wi-Fi; -1 = it failed.
// Draws immediately, because nothing else runs while the update is received.
void uiShowUpdate(int percent);

// Font for text that comes from outside (song titles, playlist names):
// Latin, with Hebrew as a fallback.
const lv_font_t* uiTextFont();

// ui_spotify.cpp: the Spotify page (playlists). onBack returns to the main screen.
lv_obj_t* uiSpotifyCreate(void (*onBack)());
void uiSpotifyShown();  // call when the page is opened
void uiSpotifyLoop();   // call while it is on screen
