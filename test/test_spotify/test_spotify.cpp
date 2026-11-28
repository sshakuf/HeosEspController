#include <stdio.h>

#include <initializer_list>
#include <string>

#include <unity.h>

#include "spotify_protocol.h"

void setUp() {}
void tearDown() {}

void test_token_reply() {
  char access[64], refresh[64];
  uint32_t expires = 0;
  TEST_ASSERT_TRUE(spotifyParseToken(
      R"({"access_token":"AAA.bbb-ccc","token_type":"Bearer","expires_in":3600,"scope":"x y"})", access,
      sizeof(access), expires, refresh, sizeof(refresh)));
  TEST_ASSERT_EQUAL_STRING("AAA.bbb-ccc", access);
  TEST_ASSERT_EQUAL_UINT32(3600, expires);
  TEST_ASSERT_EQUAL_STRING("", refresh);  // not rotated
}

void test_token_reply_with_rotated_refresh_token() {
  char access[64], refresh[64];
  uint32_t expires = 0;
  spotifyParseToken(R"({"access_token":"A","expires_in":3600,"refresh_token":"NEW"})", access, sizeof(access),
                    expires, refresh, sizeof(refresh));
  TEST_ASSERT_EQUAL_STRING("NEW", refresh);
}

void test_token_error_or_too_long_is_rejected() {
  char access[8], refresh[8];
  uint32_t expires = 0;
  TEST_ASSERT_FALSE(spotifyParseToken(R"({"error":"invalid_grant"})", access, sizeof(access), expires, refresh,
                                      sizeof(refresh)));
  TEST_ASSERT_FALSE(spotifyParseToken(R"({"access_token":"0123456789","expires_in":3600})", access,
                                      sizeof(access), expires, refresh, sizeof(refresh)));
  TEST_ASSERT_FALSE(spotifyParseToken("<html>", access, sizeof(access), expires, refresh, sizeof(refresh)));
}

static const char* DEVICES =
    R"({"devices":[{"id":"phone1","is_active":true,"name":"My iPhone","type":"Smartphone"},)"
    R"({"id":"avr9","is_active":false,"name":"Marantz SR5015","type":"AVR"},)"
    R"({"id":"spk3","is_active":false,"name":"Kitchen Speaker","type":"Speaker"}]})";

void test_device_prefers_the_named_one() {
  char id[48];
  TEST_ASSERT_TRUE(spotifyPickDevice(DEVICES, "kitchen", id, sizeof(id)));
  TEST_ASSERT_EQUAL_STRING("spk3", id);
}

void test_device_defaults_to_the_receiver_not_the_active_phone() {
  char id[48];
  TEST_ASSERT_TRUE(spotifyPickDevice(DEVICES, "", id, sizeof(id)));
  TEST_ASSERT_EQUAL_STRING("avr9", id);
}

void test_device_named_but_absent_is_not_found() {
  // Never start music on some other device when the wanted one is missing.
  char id[48];
  TEST_ASSERT_FALSE(spotifyPickDevice(DEVICES, "bedroom", id, sizeof(id)));
}

void test_device_none_visible() {
  char id[48];
  TEST_ASSERT_FALSE(spotifyPickDevice(R"({"devices":[]})", "", id, sizeof(id)));
  TEST_ASSERT_FALSE(spotifyPickDevice(R"({"devices":[{"id":"p","is_active":true,"name":"Phone","type":"Smartphone"}]})",
                                      "", id, sizeof(id)));
}

void test_playlist_page() {
  // Shape as returned today: a null entry can appear, and names can be long.
  std::string page =
      R"({"href":"x","items":[{"collaborative":false,"description":"d","id":"id1","name":"Morning","uri":"spotify:playlist:id1","items":{"total":3}},)"
      R"(null,)"
      R"({"id":"id2","name":"A very long playlist name that will not fit in the space we keep for it at all"}],)"
      R"("limit":50,"next":"https://api.spotify.com/v1/users/u/playlists?offset=50&limit=50","total":93})";
  SpotifyPlaylist list[4];
  size_t count = 0;
  bool more = false;
  TEST_ASSERT_TRUE(spotifyParsePlaylistPage(page, list, 4, count, more));
  TEST_ASSERT_EQUAL(2, count);
  TEST_ASSERT_TRUE(more);
  TEST_ASSERT_EQUAL_STRING("Morning", list[0].name);
  TEST_ASSERT_EQUAL_STRING("id1", list[0].id);
  TEST_ASSERT_EQUAL_STRING("id2", list[1].id);
  TEST_ASSERT_EQUAL(sizeof(list[1].name) - 1, strlen(list[1].name));
}

void test_playlist_page_appends_and_stops_when_full() {
  std::string page = R"({"items":[{"id":"a","name":"A"},{"id":"b","name":"B"},{"id":"c","name":"C"}],"next":null})";
  SpotifyPlaylist list[3];
  size_t count = 1;  // one already stored from an earlier page
  bool more = true;
  TEST_ASSERT_TRUE(spotifyParsePlaylistPage(page, list, 3, count, more));
  TEST_ASSERT_EQUAL(3, count);
  TEST_ASSERT_FALSE(more);
  TEST_ASSERT_EQUAL_STRING("A", list[1].name);
  TEST_ASSERT_EQUAL_STRING("B", list[2].name);
}

void test_playlist_name_is_not_cut_inside_a_character() {
  // Hebrew letters are two bytes each in UTF-8; a cut must fall between letters.
  std::string name;
  for (int i = 0; i < 40; ++i) name += "\xD7\xA9";  // 80 bytes
  std::string page = std::string(R"({"items":[{"id":"h","name":")") + name + R"("}],"next":null})";
  SpotifyPlaylist list[1];
  size_t count = 0;
  bool more = false;
  spotifyParsePlaylistPage(page, list, 1, count, more);
  size_t len = strlen(list[0].name);
  TEST_ASSERT_TRUE(len > 0);
  TEST_ASSERT_EQUAL(0, len % 2);
  TEST_ASSERT_EQUAL_HEX8(0xA9, (uint8_t)list[0].name[len - 1]);
}

void test_playlist_error_reply() {
  std::string page = R"({"error":{"status":401,"message":"The access token expired"}})";
  SpotifyPlaylist list[1];
  size_t count = 0;
  bool more = false;
  TEST_ASSERT_FALSE(spotifyParsePlaylistPage(page, list, 1, count, more));
}

void test_play_body() {
  char b[96];
  TEST_ASSERT_TRUE(spotifyPlayBody("37i9dQZF1E4FIgyPlgKOlU", b, sizeof(b)) > 0);
  TEST_ASSERT_EQUAL_STRING(R"({"context_uri":"spotify:playlist:37i9dQZF1E4FIgyPlgKOlU"})", b);
  TEST_ASSERT_EQUAL(0, spotifyPlayBody("37i9dQZF1E4FIgyPlgKOlU", b, 20));
}

static void fill(SpotifyPlaylist* list, std::initializer_list<const char*> ids) {
  size_t i = 0;
  for (auto id : ids) {
    strcpy(list[i].id, id);
    strcpy(list[i].name, id);
    ++i;
  }
}

void test_recent_most_recent_first() {
  RecentList r;
  recentTouch(r, "a");
  recentTouch(r, "b");
  recentTouch(r, "c");
  TEST_ASSERT_EQUAL(3, r.count);
  TEST_ASSERT_EQUAL_STRING("c", r.id[0]);
  TEST_ASSERT_EQUAL_STRING("a", r.id[2]);
}

void test_recent_replaying_moves_to_front_without_duplicate() {
  RecentList r;
  recentTouch(r, "a");
  recentTouch(r, "b");
  recentTouch(r, "a");
  TEST_ASSERT_EQUAL(2, r.count);
  TEST_ASSERT_EQUAL_STRING("a", r.id[0]);
  TEST_ASSERT_EQUAL_STRING("b", r.id[1]);
}

void test_recent_forgets_the_oldest_when_full() {
  RecentList r;
  char id[8];
  for (size_t i = 0; i < RECENT_MAX + 3; ++i) {
    snprintf(id, sizeof(id), "p%u", (unsigned)i);
    recentTouch(r, id);
  }
  TEST_ASSERT_EQUAL(RECENT_MAX, r.count);
  snprintf(id, sizeof(id), "p%u", (unsigned)(RECENT_MAX + 2));
  TEST_ASSERT_EQUAL_STRING(id, r.id[0]);
  TEST_ASSERT_EQUAL_STRING("p3", r.id[RECENT_MAX - 1]);
}

void test_order_recent_first_then_the_rest_in_spotify_order() {
  SpotifyPlaylist list[5];
  fill(list, {"a", "b", "c", "d", "e"});
  RecentList r;
  recentTouch(r, "d");
  recentTouch(r, "gone");  // played once, since deleted from the account
  recentTouch(r, "b");     // most recent
  recentOrder(list, 5, r);
  const char* want[] = {"b", "d", "a", "c", "e"};
  for (int i = 0; i < 5; ++i) TEST_ASSERT_EQUAL_STRING(want[i], list[i].id);
}

void test_order_with_no_history_changes_nothing() {
  SpotifyPlaylist list[3];
  fill(list, {"a", "b", "c"});
  RecentList r;
  recentOrder(list, 3, r);
  TEST_ASSERT_EQUAL_STRING("a", list[0].id);
  TEST_ASSERT_EQUAL_STRING("c", list[2].id);
}

void test_recent_survives_save_and_load() {
  RecentList r, back;
  recentTouch(r, "37i9dQZF1E4FIgyPlgKOlU");
  recentTouch(r, "second");
  char text[RECENT_TEXT_MAX];
  TEST_ASSERT_TRUE(recentSave(r, text, sizeof(text)) > 0);
  recentLoad(back, text);
  TEST_ASSERT_EQUAL(2, back.count);
  TEST_ASSERT_EQUAL_STRING("second", back.id[0]);
  TEST_ASSERT_EQUAL_STRING("37i9dQZF1E4FIgyPlgKOlU", back.id[1]);
}

void test_recent_load_ignores_rubbish() {
  RecentList r;
  recentLoad(r, "");
  TEST_ASSERT_EQUAL(0, r.count);
  recentLoad(r, ",,a,,averyveryveryveryveryveryveryveryveryverylongidthatcannotbereal,b,");
  TEST_ASSERT_EQUAL(2, r.count);
  TEST_ASSERT_EQUAL_STRING("a", r.id[0]);
  TEST_ASSERT_EQUAL_STRING("b", r.id[1]);
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_token_reply);
  RUN_TEST(test_token_reply_with_rotated_refresh_token);
  RUN_TEST(test_token_error_or_too_long_is_rejected);
  RUN_TEST(test_device_prefers_the_named_one);
  RUN_TEST(test_device_defaults_to_the_receiver_not_the_active_phone);
  RUN_TEST(test_device_named_but_absent_is_not_found);
  RUN_TEST(test_device_none_visible);
  RUN_TEST(test_playlist_page);
  RUN_TEST(test_playlist_page_appends_and_stops_when_full);
  RUN_TEST(test_playlist_name_is_not_cut_inside_a_character);
  RUN_TEST(test_playlist_error_reply);
  RUN_TEST(test_play_body);
  RUN_TEST(test_recent_most_recent_first);
  RUN_TEST(test_recent_replaying_moves_to_front_without_duplicate);
  RUN_TEST(test_recent_forgets_the_oldest_when_full);
  RUN_TEST(test_order_recent_first_then_the_rest_in_spotify_order);
  RUN_TEST(test_order_with_no_history_changes_nothing);
  RUN_TEST(test_recent_survives_save_and_load);
  RUN_TEST(test_recent_load_ignores_rubbish);
  return UNITY_END();
}
