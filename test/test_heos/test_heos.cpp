#include <string.h>

#include <string>

#include <unity.h>

#include "heos_protocol.h"

void setUp() {}
void tearDown() {}

// First line is real output from the owner's receiver (serial removed).
static const char* PLAYERS =
    R"({"heos":{"command":"player/get_players","result":"success","message":""},"payload":[{"name":"Marantz SR5015","pid":-1966420925,"model":"Marantz SR5015","version":"3.139.175","ip":"192.168.0.58","network":"wired","lineout":0,"serial":"X"}]})";
static const char* STATE =
    R"({"heos":{"command":"player/get_play_state","result":"success","message":"pid=-1966420925&state=pause"}})";
static const char* EVENT =
    R"({"heos":{"command":"event/player_state_changed","message":"pid=-1966420925&state=play"}})";
static const char* STOPPED =
    R"({"heos":{"command":"event/player_state_changed","message":"pid=7&state=stop"}})";
static const char* FAIL =
    R"({"heos":{"command":"player/set_play_state","result":"fail","message":"eid=2&text=ID Not Valid&pid=1"}})";
static const char* BUSY =
    R"({"heos":{"command":"player/get_players","result":"success","message":"command under process"}})";
static const char* NO_PLAYERS =
    R"({"heos":{"command":"player/get_players","result":"success","message":""},"payload":[]})";

void test_players() {
  HeosMsg m;
  TEST_ASSERT_TRUE(heosParse(PLAYERS, m));
  TEST_ASSERT_EQUAL(HeosMsg::Players, m.kind);
  TEST_ASSERT_EQUAL_INT32(-1966420925, m.pid);
}

void test_play_state_reply() {
  HeosMsg m;
  TEST_ASSERT_TRUE(heosParse(STATE, m));
  TEST_ASSERT_EQUAL(HeosMsg::PlayStateReply, m.kind);
  TEST_ASSERT_EQUAL((int)PlayState::Paused, (int)m.state);
  TEST_ASSERT_EQUAL_INT32(-1966420925, m.pid);
}

void test_play_state_event() {
  HeosMsg m;
  heosParse(EVENT, m);
  TEST_ASSERT_EQUAL(HeosMsg::PlayStateEvent, m.kind);
  TEST_ASSERT_EQUAL((int)PlayState::Playing, (int)m.state);
  heosParse(STOPPED, m);
  TEST_ASSERT_EQUAL((int)PlayState::Stopped, (int)m.state);
  TEST_ASSERT_EQUAL_INT32(7, m.pid);
}

void test_failed_command() {
  HeosMsg m;
  heosParse(FAIL, m);
  TEST_ASSERT_EQUAL(HeosMsg::Failed, m.kind);
}

void test_only_playback_failures_ask_for_a_requery() {
  // A failing get_play_state must not be answered with another get_play_state, forever.
  HeosMsg m;
  heosParse(R"({"heos":{"command":"player/get_play_state","result":"fail","message":"eid=2&text=ID Not Valid"}})", m);
  TEST_ASSERT_EQUAL(HeosMsg::Other, m.kind);
  heosParse(R"({"heos":{"command":"player/play_next","result":"fail","message":"eid=13&text=Processing previous command"}})", m);
  TEST_ASSERT_EQUAL(HeosMsg::Failed, m.kind);
}

void test_command_under_process_is_not_an_answer() {
  HeosMsg m;
  heosParse(BUSY, m);
  TEST_ASSERT_EQUAL(HeosMsg::Other, m.kind);
}

void test_empty_player_list_is_not_players() {
  HeosMsg m;
  TEST_ASSERT_TRUE(heosParse(NO_PLAYERS, m));
  TEST_ASSERT_EQUAL(HeosMsg::Other, m.kind);
}

static const char* NOW_PLAYING =
    R"({"heos":{"command":"player/get_now_playing_media","result":"success","message":"pid=-1966420925"},"payload":{"type":"song","song":"Taste Back","album":"Some Album","artist":"Harry Styles","image_url":"http://x/y.jpg","album_id":"1","mid":"2","qid":1,"sid":4},"options":[]})";

void test_now_playing_song_and_artist() {
  HeosMsg m;
  TEST_ASSERT_TRUE(heosParse(NOW_PLAYING, m));
  TEST_ASSERT_EQUAL(HeosMsg::NowPlaying, m.kind);
  TEST_ASSERT_EQUAL_INT32(-1966420925, m.pid);
  TEST_ASSERT_EQUAL_STRING("Taste Back - Harry Styles", m.title);
}

void test_now_playing_station_without_song() {
  HeosMsg m;
  heosParse(R"({"heos":{"command":"player/get_now_playing_media","result":"success","message":"pid=1"},"payload":{"type":"station","song":"","station":"Radio One","artist":"","album":""}})", m);
  TEST_ASSERT_EQUAL(HeosMsg::NowPlaying, m.kind);
  TEST_ASSERT_EQUAL_STRING("Radio One", m.title);
}

void test_now_playing_nothing() {
  HeosMsg m;
  heosParse(R"({"heos":{"command":"player/get_now_playing_media","result":"success","message":"pid=1"},"payload":{}})", m);
  TEST_ASSERT_EQUAL(HeosMsg::NowPlaying, m.kind);
  TEST_ASSERT_EQUAL_STRING("", m.title);
}

void test_now_playing_long_title_is_cut_between_characters() {
  std::string song;
  for (int i = 0; i < 80; ++i) song += "\xD7\xA9";  // 160 bytes of two-byte letters
  std::string line = std::string(R"({"heos":{"command":"player/get_now_playing_media","result":"success","message":"pid=1"},"payload":{"song":")") + song + R"("}})";
  HeosMsg m;
  heosParse(line.c_str(), m);
  size_t len = strlen(m.title);
  TEST_ASSERT_TRUE(len > 0 && len < sizeof(m.title));
  TEST_ASSERT_EQUAL(0, len % 2);
}

void test_now_playing_changed_event() {
  HeosMsg m;
  heosParse(R"({"heos":{"command":"event/player_now_playing_changed","message":"pid=-1966420925"}})", m);
  TEST_ASSERT_EQUAL(HeosMsg::NowPlayingChanged, m.kind);
  TEST_ASSERT_EQUAL_INT32(-1966420925, m.pid);
}

void test_garbage() {
  HeosMsg m;
  TEST_ASSERT_FALSE(heosParse("not json", m));
  TEST_ASSERT_FALSE(heosParse("", m));
}

void test_commands() {
  char b[96];
  heosCmdSetPlayState(-1966420925, true, b, 96);
  TEST_ASSERT_EQUAL_STRING("heos://player/set_play_state?pid=-1966420925&state=play", b);
  heosCmdSetPlayState(5, false, b, 96);
  TEST_ASSERT_EQUAL_STRING("heos://player/set_play_state?pid=5&state=pause", b);
  heosCmdRegisterEvents(b, 96);
  TEST_ASSERT_EQUAL_STRING("heos://system/register_for_change_events?enable=on", b);
  heosCmdGetPlayers(b, 96);
  TEST_ASSERT_EQUAL_STRING("heos://player/get_players", b);
  heosCmdGetPlayState(-3, b, 96);
  TEST_ASSERT_EQUAL_STRING("heos://player/get_play_state?pid=-3", b);
  heosCmdGetNowPlaying(7, b, 96);
  TEST_ASSERT_EQUAL_STRING("heos://player/get_now_playing_media?pid=7", b);
  heosCmdPlayNext(-1966420925, b, 96);
  TEST_ASSERT_EQUAL_STRING("heos://player/play_next?pid=-1966420925", b);
  TEST_ASSERT_EQUAL(0, heosCmdGetPlayers(b, 10));
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_players);
  RUN_TEST(test_play_state_reply);
  RUN_TEST(test_play_state_event);
  RUN_TEST(test_failed_command);
  RUN_TEST(test_only_playback_failures_ask_for_a_requery);
  RUN_TEST(test_command_under_process_is_not_an_answer);
  RUN_TEST(test_empty_player_list_is_not_players);
  RUN_TEST(test_now_playing_song_and_artist);
  RUN_TEST(test_now_playing_station_without_song);
  RUN_TEST(test_now_playing_nothing);
  RUN_TEST(test_now_playing_long_title_is_cut_between_characters);
  RUN_TEST(test_now_playing_changed_event);
  RUN_TEST(test_garbage);
  RUN_TEST(test_commands);
  return UNITY_END();
}
