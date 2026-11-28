#include <unity.h>

#include "geometry.h"

void setUp() {}
void tearDown() {}

#define HIT(x, y) ((int)hitTest((x), (y)))

void test_buttons() {
  TEST_ASSERT_EQUAL((int)Hit::PlayPause, HIT(233, 233));
  TEST_ASSERT_EQUAL((int)Hit::PlayPause, HIT(233 + 40, 233));
  TEST_ASSERT_EQUAL((int)Hit::Spotify, HIT(233, 372));
  TEST_ASSERT_EQUAL((int)Hit::Spotify, HIT(233 - 30, 372));
}

void test_next_button_above_play() {
  TEST_ASSERT_EQUAL((int)Hit::Next, HIT(233, 126));
  TEST_ASSERT_EQUAL((int)Hit::Next, HIT(233 + 30, 126));
  TEST_ASSERT_EQUAL((int)Hit::Next, HIT(233, 126 - 30));
  TEST_ASSERT_EQUAL((int)Hit::PlayPause, HIT(233, 233 - 40));   // play/pause keeps its own area
  TEST_ASSERT_EQUAL((int)Hit::Zone2Half, HIT(233 + 45, 126));   // just beside it is still the half
}

void test_halves() {
  TEST_ASSERT_EQUAL((int)Hit::MainHalf, HIT(120, 233));
  TEST_ASSERT_EQUAL((int)Hit::Zone2Half, HIT(346, 233));
  TEST_ASSERT_EQUAL((int)Hit::MainHalf, HIT(233 - 50, 233));  // just outside play/pause
  TEST_ASSERT_EQUAL((int)Hit::Zone2Half, HIT(300, 120));
}

void test_arcs() {
  TEST_ASSERT_EQUAL((int)Hit::MainArc, HIT(20, 233));
  TEST_ASSERT_EQUAL((int)Hit::Zone2Arc, HIT(446, 233));
  TEST_ASSERT_EQUAL((int)Hit::MainArc, HIT(0, 233));      // very edge
  TEST_ASSERT_EQUAL((int)Hit::MainArc, HIT(233 - 181, 233));
  TEST_ASSERT_EQUAL((int)Hit::MainHalf, HIT(233 - 179, 233));
}

void test_gaps_and_outside() {
  TEST_ASSERT_EQUAL((int)Hit::None, HIT(233, 455));  // bottom gap between the arcs
  TEST_ASSERT_EQUAL((int)Hit::None, HIT(233, 10));   // top gap
  TEST_ASSERT_EQUAL((int)Hit::None, HIT(-5, 900));   // off the panel
  TEST_ASSERT_EQUAL((int)Hit::None, HIT(5, 5));      // corner outside the circle
}

void test_level_midpoint_and_clamps() {
  TEST_ASSERT_EQUAL(30, arcLevel(Zone::Main, 20, 233, 60));   // 90 degrees = halfway
  TEST_ASSERT_EQUAL(30, arcLevel(Zone::Zone2, 446, 233, 60));
  TEST_ASSERT_EQUAL(0, arcLevel(Zone::Main, 200, 460, 60));   // below the arc start
  TEST_ASSERT_EQUAL(60, arcLevel(Zone::Zone2, 260, 5, 60));   // above the arc end
  TEST_ASSERT_EQUAL(60, arcLevel(Zone::Main, 200, 5, 60));
  TEST_ASSERT_EQUAL(25, arcLevel(Zone::Main, 20, 233, 50));   // scales with the limit
}

void test_level_rises_going_up_the_arc() {
  uint8_t low = arcLevel(Zone::Main, 60, 350, 60);
  uint8_t mid = arcLevel(Zone::Main, 20, 233, 60);
  uint8_t high = arcLevel(Zone::Main, 60, 116, 60);
  TEST_ASSERT_TRUE(low < mid);
  TEST_ASSERT_TRUE(mid < high);
}

void test_level_wrong_side_clamps_not_wraps() {
  // Finger drifts across the centre line while dragging the Main arc near the top.
  TEST_ASSERT_EQUAL(60, arcLevel(Zone::Main, 240, 5, 60));
  TEST_ASSERT_EQUAL(0, arcLevel(Zone::Main, 240, 460, 60));
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_buttons);
  RUN_TEST(test_next_button_above_play);
  RUN_TEST(test_halves);
  RUN_TEST(test_arcs);
  RUN_TEST(test_gaps_and_outside);
  RUN_TEST(test_level_midpoint_and_clamps);
  RUN_TEST(test_level_rises_going_up_the_arc);
  RUN_TEST(test_level_wrong_side_clamps_not_wraps);
  return UNITY_END();
}
