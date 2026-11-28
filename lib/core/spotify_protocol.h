#pragma once

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include <ArduinoJson.h>

#include "utf8.h"

// Spotify Web API: the few replies and requests the remote uses. No sockets here.

struct SpotifyPlaylist {
  char name[64];
  char id[40];
};

// Token endpoint reply. `newRefresh` is "" unless Spotify rotated the refresh token.
// false on an error reply, bad JSON, or a token too long for the buffers.
bool spotifyParseToken(const char* json, char* access, size_t accessLen, uint32_t& expiresInSeconds,
                       char* newRefresh, size_t refreshLen);

// Picks the device to play on from a /me/player/devices reply.
// With a preferred name: the device whose name contains it (any case), or nothing.
// Without: the AV receiver. Never falls back to some other device.
bool spotifyPickDevice(const char* json, const char* preferName, char* idOut, size_t idLen);

// Body for PUT /me/player/play. Returns its length, 0 if it does not fit.
size_t spotifyPlayBody(const char* playlistId, char* out, size_t n);

// Playlists played from this remote, most recent first. Kept across restarts.
constexpr size_t RECENT_MAX = 20;
constexpr size_t RECENT_TEXT_MAX = RECENT_MAX * 41 + 1;
struct RecentList {
  char id[RECENT_MAX][40];
  size_t count = 0;
};
// Records a play: moves the id to the front (no duplicates), forgetting the oldest when full.
void recentTouch(RecentList& r, const char* id);
// Reorders the list: recently played first, most recent at the top, then
// everything else in the order Spotify gave. Ids no longer in the list are skipped.
void recentOrder(SpotifyPlaylist* list, size_t count, const RecentList& r);
// Text form for storage: ids separated by commas, most recent first.
size_t recentSave(const RecentList& r, char* out, size_t n);
void recentLoad(RecentList& r, const char* text);

// One page of /me/playlists. Appends to out[count...] up to max and advances count;
// hasNext says whether another page exists. `input` is anything ArduinoJson can
// read: a std::string in tests, the HTTP stream on the device (so a 100 KB page
// never has to fit in memory). false on an error reply or bad JSON.
template <typename Input>
bool spotifyParsePlaylistPage(Input& input, SpotifyPlaylist* out, size_t max, size_t& count, bool& hasNext) {
  JsonDocument filter;
  filter["items"][0]["name"] = true;
  filter["items"][0]["id"] = true;
  filter["next"] = true;

  JsonDocument doc;
  if (deserializeJson(doc, input, DeserializationOption::Filter(filter))) return false;
  JsonArrayConst items = doc["items"].as<JsonArrayConst>();
  if (items.isNull()) return false;

  for (JsonObjectConst item : items) {
    if (count >= max) break;
    const char* name = item["name"] | "";
    const char* id = item["id"] | "";
    if (!*id || strlen(id) >= sizeof(out[count].id)) continue;  // also skips null entries
    utf8Copy(out[count].name, sizeof(out[count].name), *name ? name : "(untitled)");
    strcpy(out[count].id, id);
    ++count;
  }
  hasNext = !doc["next"].isNull() && count < max;
  return true;
}
