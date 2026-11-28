#include "geometry.h"

#include <math.h>

static bool inCircle(int x, int y, int cx, int cy, int r) {
  long dx = x - cx, dy = y - cy;
  return dx * dx + dy * dy <= static_cast<long>(r) * r;
}

// Degrees from the downward vertical for a point `side` pixels out from the
// centre line and `dy` pixels below the centre.
static double angleDeg(double side, double dy) { return atan2(side, dy) * 180.0 / 3.14159265358979323846; }

Hit hitTest(int x, int y) {
  if (!inCircle(x, y, SCREEN_CENTRE, SCREEN_CENTRE, SCREEN_CENTRE)) return Hit::None;
  if (inCircle(x, y, PLAY_X, PLAY_Y, PLAY_RADIUS)) return Hit::PlayPause;
  if (inCircle(x, y, SPOTIFY_X, SPOTIFY_Y, SPOTIFY_RADIUS)) return Hit::Spotify;
  if (inCircle(x, y, NEXT_X, NEXT_Y, NEXT_RADIUS)) return Hit::Next;

  int dx = x - SCREEN_CENTRE, dy = y - SCREEN_CENTRE;
  bool left = dx < 0;
  if (inCircle(x, y, SCREEN_CENTRE, SCREEN_CENTRE, ARC_INNER_RADIUS - 1)) {
    return left ? Hit::MainHalf : Hit::Zone2Half;
  }
  double a = angleDeg(left ? -dx : dx, dy);
  if (a < ARC_START_DEG || a > ARC_END_DEG) return Hit::None;
  return left ? Hit::MainArc : Hit::Zone2Arc;
}

uint8_t arcLevel(Zone z, int x, int y, uint8_t limit) {
  int dx = x - SCREEN_CENTRE, dy = y - SCREEN_CENTRE;
  int side = (z == Zone::Main) ? -dx : dx;
  if (side < 0) side = 0;  // across the centre line: treat as straight up or down
  if (side == 0 && dy == 0) return 0;
  double a = angleDeg(side, dy);
  double t = (a - ARC_START_DEG) / static_cast<double>(ARC_END_DEG - ARC_START_DEG);
  if (t < 0) t = 0;
  if (t > 1) t = 1;
  return static_cast<uint8_t>(lround(t * limit));
}
