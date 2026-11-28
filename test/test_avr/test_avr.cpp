#include <string>
#include <vector>

#include <unity.h>

#include "avr_protocol.h"
#include "line_buffer.h"

void setUp() {}
void tearDown() {}

void test_power() {
  auto u = avrParseLine("ZMON");
  TEST_ASSERT_EQUAL(AvrUpdate::Power, u.kind);
  TEST_ASSERT_TRUE(u.on);
  TEST_ASSERT_EQUAL((int)Zone::Main, (int)u.zone);
  u = avrParseLine("Z2OFF");
  TEST_ASSERT_EQUAL(AvrUpdate::Power, u.kind);
  TEST_ASSERT_FALSE(u.on);
  TEST_ASSERT_EQUAL((int)Zone::Zone2, (int)u.zone);
}

void test_volume() {
  TEST_ASSERT_EQUAL(AvrUpdate::Volume, avrParseLine("MV42").kind);
  TEST_ASSERT_EQUAL(42, avrParseLine("MV42").level);
  TEST_ASSERT_EQUAL((int)Zone::Main, (int)avrParseLine("MV42").zone);
  TEST_ASSERT_EQUAL(AvrUpdate::Volume, avrParseLine("Z236").kind);
  TEST_ASSERT_EQUAL(36, avrParseLine("Z236").level);
  TEST_ASSERT_EQUAL((int)Zone::Zone2, (int)avrParseLine("Z236").zone);
}

void test_half_steps() {
  TEST_ASSERT_EQUAL(42, avrParseLine("MV425").level);
  TEST_ASSERT_EQUAL(36, avrParseLine("Z2365").level);
}

void test_max_volume() {
  auto u = avrParseLine("MVMAX 98");
  TEST_ASSERT_EQUAL(AvrUpdate::MaxVolume, u.kind);
  TEST_ASSERT_EQUAL(98, u.level);
  TEST_ASSERT_EQUAL(80, avrParseLine("MVMAX 805").level);
}

void test_mute() {
  auto u = avrParseLine("MUON");
  TEST_ASSERT_EQUAL(AvrUpdate::Mute, u.kind);
  TEST_ASSERT_TRUE(u.on);
  TEST_ASSERT_EQUAL((int)Zone::Main, (int)u.zone);
  u = avrParseLine("Z2MUOFF");
  TEST_ASSERT_EQUAL(AvrUpdate::Mute, u.kind);
  TEST_ASSERT_FALSE(u.on);
  TEST_ASSERT_EQUAL((int)Zone::Zone2, (int)u.zone);
}

void test_lookalikes_are_ignored() {
  for (auto s : {"Z2NET", "Z2SLPOFF", "SVOFF", "SINET", "PWON", "", "Z2SLP120", "PWSTANDBYX", "Z2", "MV", "MVX1", "Z2ONX",
                 "MV4", "MV4250", "Z24a", "MVMAX", "ZMONX"}) {
    TEST_ASSERT_EQUAL_MESSAGE(AvrUpdate::None, avrParseLine(s).kind, s);
  }
}

void test_standby_is_reported() {
  TEST_ASSERT_EQUAL(AvrUpdate::Standby, avrParseLine("PWSTANDBY").kind);
  TEST_ASSERT_EQUAL(AvrUpdate::None, avrParseLine("PWON").kind);
}

void test_select_heos_source_command() {
  char b[8];
  TEST_ASSERT_EQUAL(5, avrHeosSourceCmd(Zone::Main, b, 8));
  TEST_ASSERT_EQUAL_STRING("SINET", b);
  avrHeosSourceCmd(Zone::Zone2, b, 8);
  TEST_ASSERT_EQUAL_STRING("Z2NET", b);
  TEST_ASSERT_EQUAL(0, avrHeosSourceCmd(Zone::Main, b, 5));
  // The receiver echoes these; they must not be mistaken for volume or power.
  TEST_ASSERT_EQUAL(AvrUpdate::None, avrParseLine("SINET").kind);
  TEST_ASSERT_EQUAL(AvrUpdate::None, avrParseLine("Z2NET").kind);
}

void test_commands() {
  char b[8];
  TEST_ASSERT_EQUAL(5, avrPowerCmd(Zone::Zone2, false, b, 8));
  TEST_ASSERT_EQUAL_STRING("Z2OFF", b);
  avrPowerCmd(Zone::Main, true, b, 8);
  TEST_ASSERT_EQUAL_STRING("ZMON", b);
  avrVolumeCmd(Zone::Main, 35, b, 8);
  TEST_ASSERT_EQUAL_STRING("MV35", b);
  avrVolumeCmd(Zone::Zone2, 7, b, 8);
  TEST_ASSERT_EQUAL_STRING("Z207", b);
  TEST_ASSERT_EQUAL(0, avrVolumeCmd(Zone::Main, 35, b, 3));
  TEST_ASSERT_EQUAL(0, avrVolumeCmd(Zone::Main, 99, b, 8));  // above the receiver's scale
}

static std::vector<std::string> feedAll(const char* delim, std::initializer_list<const char*> chunks) {
  LineBuffer<64> lb(delim);
  std::vector<std::string> out;
  for (auto c : chunks) lb.feed(c, strlen(c), [&](const char* l) { out.emplace_back(l); });
  return out;
}

void test_lines_split_across_reads() {
  auto v = feedAll("\r", {"ZMO", "N\rMV4", "2\r"});
  TEST_ASSERT_EQUAL(2, v.size());
  TEST_ASSERT_EQUAL_STRING("ZMON", v[0].c_str());
  TEST_ASSERT_EQUAL_STRING("MV42", v[1].c_str());
}

void test_lines_batched_in_one_read() {
  auto v = feedAll("\r", {"Z2ON\rZ2NET\rZ242\r"});
  TEST_ASSERT_EQUAL(3, v.size());
  TEST_ASSERT_EQUAL_STRING("Z2ON", v[0].c_str());
  TEST_ASSERT_EQUAL_STRING("Z2NET", v[1].c_str());
  TEST_ASSERT_EQUAL_STRING("Z242", v[2].c_str());
}

void test_lines_crlf_delimiter_split() {
  auto v = feedAll("\r\n", {"{a}\r", "\n{b}\r\n"});
  TEST_ASSERT_EQUAL(2, v.size());
  TEST_ASSERT_EQUAL_STRING("{a}", v[0].c_str());
  TEST_ASSERT_EQUAL_STRING("{b}", v[1].c_str());
}

void test_lines_overlong_is_dropped_whole() {
  LineBuffer<8> lb("\r");
  std::vector<std::string> out;
  auto on = [&](const char* l) { out.emplace_back(l); };
  lb.feed("01234567890123456789", 20, on);
  lb.feed("\rOK\r", 4, on);
  TEST_ASSERT_EQUAL(1, out.size());
  TEST_ASSERT_EQUAL_STRING("OK", out[0].c_str());
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_power);
  RUN_TEST(test_volume);
  RUN_TEST(test_half_steps);
  RUN_TEST(test_max_volume);
  RUN_TEST(test_mute);
  RUN_TEST(test_lookalikes_are_ignored);
  RUN_TEST(test_standby_is_reported);
  RUN_TEST(test_select_heos_source_command);
  RUN_TEST(test_commands);
  RUN_TEST(test_lines_split_across_reads);
  RUN_TEST(test_lines_batched_in_one_read);
  RUN_TEST(test_lines_crlf_delimiter_split);
  RUN_TEST(test_lines_overlong_is_dropped_whole);
  return UNITY_END();
}
