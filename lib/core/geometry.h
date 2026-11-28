#pragma once

#include <stdint.h>

#include "avr_protocol.h"

// Touch geometry for the round 466x466 screen. Centre (233,233), y grows downward.
// Angles are measured from the downward vertical: 0 at the bottom, 90 at the
// side, 180 at the top, on whichever side the point is.

constexpr int SCREEN_SIZE = 466;
constexpr int SCREEN_CENTRE = 233;
constexpr int ARC_INNER_RADIUS = 180;   // the arc touch strip is from here to the edge
constexpr int ARC_START_DEG = 25;       // level 0
constexpr int ARC_END_DEG = 155;        // level = limit
constexpr int PLAY_X = 233, PLAY_Y = 233, PLAY_RADIUS = 44;
constexpr int SPOTIFY_X = 233, SPOTIFY_Y = 372, SPOTIFY_RADIUS = 38;
constexpr int NEXT_X = 233, NEXT_Y = 126, NEXT_RADIUS = 36;  // next track, above play/pause

enum class Hit : uint8_t { None, MainArc, Zone2Arc, MainHalf, Zone2Half, PlayPause, Spotify, Next };

// What a touch at (x,y) lands on. Main is the left half, Zone 2 the right.
Hit hitTest(int x, int y);

// Level 0..limit for a touch along that zone's arc. Beyond either end of the
// arc, or across the centre line, it clamps to 0 or limit; it never wraps.
uint8_t arcLevel(Zone z, int x, int y, uint8_t limit);
