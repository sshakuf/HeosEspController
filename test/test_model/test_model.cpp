#include <initializer_list>

#include <unity.h>

#include "model.h"

void setUp() {}
void tearDown() {}

static Model withZoneOn(Zone z, uint8_t vol) {
  Model m;
  m.zone[(int)z].known = true;
  m.zone[(int)z].on = true;
  m.zone[(int)z].volume = vol;
  return m;
}

void test_apply_power_reports_change_once() {
  Model m;
  AvrUpdate u;
  u.kind = AvrUpdate::Power;
  u.zone = Zone::Zone2;
  u.on = true;
  TEST_ASSERT_TRUE(modelApply(m, u));
  TEST_ASSERT_TRUE(m.zone[1].on);
  TEST_ASSERT_TRUE(m.zone[1].known);
  TEST_ASSERT_FALSE(m.zone[0].known);
  TEST_ASSERT_FALSE(modelApply(m, u));
}

void test_apply_power_off_is_a_change_from_unknown() {
  Model m;
  AvrUpdate u;
  u.kind = AvrUpdate::Power;
  u.zone = Zone::Main;
  u.on = false;
  TEST_ASSERT_TRUE(modelApply(m, u));
  TEST_ASSERT_TRUE(m.zone[0].known);
  TEST_ASSERT_FALSE(m.zone[0].on);
}

void test_apply_volume_and_mute() {
  Model m;
  AvrUpdate u;
  u.kind = AvrUpdate::Volume;
  u.zone = Zone::Main;
  u.level = 35;
  TEST_ASSERT_TRUE(modelApply(m, u));
  TEST_ASSERT_EQUAL(35, m.zone[0].volume);
  TEST_ASSERT_FALSE(modelApply(m, u));
  u.kind = AvrUpdate::Mute;
  u.on = true;
  TEST_ASSERT_TRUE(modelApply(m, u));
  TEST_ASSERT_TRUE(m.zone[0].muted);
}

void test_apply_max_and_none() {
  Model m;
  AvrUpdate u;
  u.kind = AvrUpdate::MaxVolume;
  u.level = 80;
  TEST_ASSERT_TRUE(modelApply(m, u));
  TEST_ASSERT_EQUAL(80, m.receiverMax);
  AvrUpdate none;
  TEST_ASSERT_FALSE(modelApply(m, none));
}

void test_standby_turns_both_zones_off() {
  Model m = withZoneOn(Zone::Main, 30);
  m.zone[1].known = m.zone[1].on = true;
  AvrUpdate u;
  u.kind = AvrUpdate::Standby;
  TEST_ASSERT_TRUE(modelApply(m, u));
  TEST_ASSERT_TRUE(m.zone[0].known && !m.zone[0].on);
  TEST_ASSERT_TRUE(m.zone[1].known && !m.zone[1].on);
  TEST_ASSERT_FALSE(modelApply(m, u));
}

// The last check before a command is written to the socket.
void test_send_gate_blocks_volume_for_off_zone() {
  Model m = withZoneOn(Zone::Zone2, 30);
  TEST_ASSERT_TRUE(avrSendAllowed(m, "Z235", 60));
  TEST_ASSERT_FALSE(avrSendAllowed(m, "MV35", 60));   // Main is unknown
  m.zone[0].known = true;                             // Main known but off
  TEST_ASSERT_FALSE(avrSendAllowed(m, "MV35", 60));
  m.zone[1].on = false;                               // Zone 2 went off after the command was queued
  TEST_ASSERT_FALSE(avrSendAllowed(m, "Z235", 60));
}

void test_send_gate_blocks_volume_above_limit() {
  Model m = withZoneOn(Zone::Main, 30);
  TEST_ASSERT_TRUE(avrSendAllowed(m, "MV60", 60));
  TEST_ASSERT_FALSE(avrSendAllowed(m, "MV61", 60));
  m.receiverMax = 50;
  TEST_ASSERT_FALSE(avrSendAllowed(m, "MV55", 60));
}

void test_send_gate_lets_everything_else_through() {
  Model m;  // nothing known
  for (auto c : {"ZMON", "Z2OFF", "MV?", "Z2?", "PW?", "Z2MU?"}) TEST_ASSERT_TRUE_MESSAGE(avrSendAllowed(m, c, 60), c);
}

void test_limit_is_lower_of_cap_and_receiver_max() {
  Model m;
  TEST_ASSERT_EQUAL(60, volumeLimit(m, 60));
  m.receiverMax = 50;
  TEST_ASSERT_EQUAL(50, volumeLimit(m, 60));
}

void test_off_zone_is_never_sent_volume() {
  Model m;
  m.zone[0].known = true;
  m.zone[0].on = false;
  uint8_t o = 0;
  TEST_ASSERT_FALSE(volumeRequest(m, Zone::Main, 30, 60, o));
}

void test_unknown_zone_is_never_sent_volume() {
  Model m;
  uint8_t o = 0;
  TEST_ASSERT_FALSE(volumeRequest(m, Zone::Zone2, 30, 60, o));
}

void test_request_is_clamped_to_limit() {
  Model m = withZoneOn(Zone::Zone2, 30);
  uint8_t o = 0;
  TEST_ASSERT_TRUE(volumeRequest(m, Zone::Zone2, 95, 60, o));
  TEST_ASSERT_EQUAL(60, o);
  TEST_ASSERT_TRUE(volumeRequest(m, Zone::Zone2, -4, 60, o));
  TEST_ASSERT_EQUAL(0, o);
  m.receiverMax = 40;
  volumeRequest(m, Zone::Zone2, 55, 60, o);
  TEST_ASSERT_EQUAL(40, o);
  TEST_ASSERT_TRUE(volumeRequest(m, Zone::Zone2, 33, 60, o));
  TEST_ASSERT_EQUAL(33, o);
}

void test_rate_limiter_spaces_sends() {
  RateLimiter r(200);
  uint8_t s = 0;
  TEST_ASSERT_TRUE(r.offer(30, 1000, s));
  TEST_ASSERT_EQUAL(30, s);
  TEST_ASSERT_FALSE(r.offer(31, 1050, s));
  TEST_ASSERT_FALSE(r.offer(32, 1100, s));
  TEST_ASSERT_TRUE(r.offer(33, 1200, s));
  TEST_ASSERT_EQUAL(33, s);
  TEST_ASSERT_FALSE(r.flush(s));
}

void test_rate_limiter_does_not_repeat_same_value() {
  RateLimiter r(200);
  uint8_t s = 0;
  r.offer(30, 0, s);
  TEST_ASSERT_FALSE(r.offer(30, 500, s));
}

void test_flush_sends_latest_unsent_value_once() {
  RateLimiter r(200);
  uint8_t s = 0;
  r.offer(30, 0, s);
  r.offer(35, 50, s);
  TEST_ASSERT_TRUE(r.flush(s));
  TEST_ASSERT_EQUAL(35, s);
  TEST_ASSERT_FALSE(r.flush(s));
}

void test_cancel_drops_pending_value() {  // zone went off mid-drag
  RateLimiter r(200);
  uint8_t s = 0;
  r.offer(30, 0, s);
  r.offer(35, 50, s);
  r.cancel();
  TEST_ASSERT_FALSE(r.flush(s));
}

void test_poll_releases_a_resting_value_after_the_interval() {
  // Finger slides fast then rests: the last value must go out without waiting for release.
  RateLimiter r(200);
  uint8_t s = 0;
  r.offer(30, 1000, s);
  r.offer(40, 1050, s);
  TEST_ASSERT_FALSE(r.poll(1100, s));
  TEST_ASSERT_TRUE(r.poll(1200, s));
  TEST_ASSERT_EQUAL(40, s);
  TEST_ASSERT_FALSE(r.poll(1500, s));
  TEST_ASSERT_FALSE(r.offer(40, 1600, s));  // already sent in this drag
  TEST_ASSERT_FALSE(r.flush(s));
}

void test_rate_limiter_survives_clock_wrap() {
  RateLimiter r(200);
  uint8_t s = 0;
  TEST_ASSERT_TRUE(r.offer(10, 0xFFFFFF00u, s));
  TEST_ASSERT_FALSE(r.offer(11, 0xFFFFFF50u, s));
  TEST_ASSERT_TRUE(r.offer(12, 0x00000010u, s));  // 272 ms later, across the wrap
  TEST_ASSERT_EQUAL(12, s);
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_apply_power_reports_change_once);
  RUN_TEST(test_apply_power_off_is_a_change_from_unknown);
  RUN_TEST(test_apply_volume_and_mute);
  RUN_TEST(test_apply_max_and_none);
  RUN_TEST(test_standby_turns_both_zones_off);
  RUN_TEST(test_send_gate_blocks_volume_for_off_zone);
  RUN_TEST(test_send_gate_blocks_volume_above_limit);
  RUN_TEST(test_send_gate_lets_everything_else_through);
  RUN_TEST(test_limit_is_lower_of_cap_and_receiver_max);
  RUN_TEST(test_off_zone_is_never_sent_volume);
  RUN_TEST(test_unknown_zone_is_never_sent_volume);
  RUN_TEST(test_request_is_clamped_to_limit);
  RUN_TEST(test_rate_limiter_spaces_sends);
  RUN_TEST(test_rate_limiter_does_not_repeat_same_value);
  RUN_TEST(test_flush_sends_latest_unsent_value_once);
  RUN_TEST(test_cancel_drops_pending_value);
  RUN_TEST(test_poll_releases_a_resting_value_after_the_interval);
  RUN_TEST(test_rate_limiter_survives_clock_wrap);
  return UNITY_END();
}
