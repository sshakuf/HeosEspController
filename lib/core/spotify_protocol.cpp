#include "spotify_protocol.h"

#include <ctype.h>
#include <stdio.h>

bool spotifyParseToken(const char* json, char* access, size_t accessLen, uint32_t& expiresInSeconds,
                       char* newRefresh, size_t refreshLen) {
  JsonDocument doc;
  if (deserializeJson(doc, json)) return false;
  const char* token = doc["access_token"] | "";
  const char* refresh = doc["refresh_token"] | "";
  if (!*token || strlen(token) >= accessLen || strlen(refresh) >= refreshLen) return false;
  strcpy(access, token);
  strcpy(newRefresh, refresh);
  expiresInSeconds = doc["expires_in"] | 3600u;
  return true;
}

static bool containsIgnoreCase(const char* haystack, const char* needle) {
  size_t n = strlen(needle);
  for (; *haystack; ++haystack) {
    size_t i = 0;
    while (i < n && haystack[i] &&
           tolower(static_cast<unsigned char>(haystack[i])) == tolower(static_cast<unsigned char>(needle[i]))) {
      ++i;
    }
    if (i == n) return true;
  }
  return n == 0;
}

bool spotifyPickDevice(const char* json, const char* preferName, char* idOut, size_t idLen) {
  JsonDocument filter;
  filter["devices"][0]["id"] = true;
  filter["devices"][0]["name"] = true;
  filter["devices"][0]["type"] = true;

  JsonDocument doc;
  if (deserializeJson(doc, json, DeserializationOption::Filter(filter))) return false;

  bool byName = preferName && *preferName;
  for (JsonObjectConst d : doc["devices"].as<JsonArrayConst>()) {
    const char* id = d["id"] | "";
    const char* name = d["name"] | "";
    const char* type = d["type"] | "";
    bool match = byName ? containsIgnoreCase(name, preferName) : strcmp(type, "AVR") == 0;
    if (match && *id && strlen(id) < idLen) {
      strcpy(idOut, id);
      return true;
    }
  }
  return false;
}

size_t spotifyPlayBody(const char* playlistId, char* out, size_t n) {
  int len = snprintf(out, n, "{\"context_uri\":\"spotify:playlist:%s\"}", playlistId);
  if (len < 0 || static_cast<size_t>(len) >= n) {
    if (n > 0) out[0] = '\0';
    return 0;
  }
  return static_cast<size_t>(len);
}

void recentTouch(RecentList& r, const char* id) {
  if (!id || !*id || strlen(id) >= sizeof(r.id[0])) return;
  size_t at = r.count;
  for (size_t i = 0; i < r.count; ++i) {
    if (strcmp(r.id[i], id) == 0) {
      at = i;
      break;
    }
  }
  if (at == r.count) {            // new: grow, or push the oldest off the end
    if (r.count < RECENT_MAX) ++r.count;
    at = r.count - 1;
  }
  for (size_t i = at; i > 0; --i) strcpy(r.id[i], r.id[i - 1]);
  strcpy(r.id[0], id);
}

void recentOrder(SpotifyPlaylist* list, size_t count, const RecentList& r) {
  size_t placed = 0;
  for (size_t k = 0; k < r.count && placed < count; ++k) {
    for (size_t i = placed; i < count; ++i) {
      if (strcmp(list[i].id, r.id[k]) != 0) continue;
      SpotifyPlaylist found = list[i];
      for (size_t j = i; j > placed; --j) list[j] = list[j - 1];  // keeps the others in order
      list[placed++] = found;
      break;
    }
  }
}

size_t recentSave(const RecentList& r, char* out, size_t n) {
  size_t len = 0;
  if (n == 0) return 0;
  out[0] = '\0';
  for (size_t i = 0; i < r.count; ++i) {
    size_t need = strlen(r.id[i]) + (i ? 1 : 0);
    if (len + need >= n) return 0;
    if (i) out[len++] = ',';
    strcpy(out + len, r.id[i]);
    len += strlen(r.id[i]);
  }
  return len;
}

void recentLoad(RecentList& r, const char* text) {
  r.count = 0;
  while (text && *text && r.count < RECENT_MAX) {
    size_t len = strcspn(text, ",");
    if (len > 0 && len < sizeof(r.id[0])) {
      memcpy(r.id[r.count], text, len);
      r.id[r.count][len] = '\0';
      ++r.count;
    }
    text += len;
    if (*text == ',') ++text;
  }
}
