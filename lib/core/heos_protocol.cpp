#include "heos_protocol.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <ArduinoJson.h>

#include "utf8.h"

// Value of `key` in a "a=1&b=2" message, copied into out. false if absent.
static bool field(const char* message, const char* key, char* out, size_t n) {
  size_t keyLen = strlen(key);
  const char* p = message;
  while (p && *p) {
    if (strncmp(p, key, keyLen) == 0 && p[keyLen] == '=') {
      const char* v = p + keyLen + 1;
      size_t len = strcspn(v, "&");
      if (len >= n) return false;
      memcpy(out, v, len);
      out[len] = '\0';
      return true;
    }
    p = strchr(p, '&');
    if (p) ++p;
  }
  return false;
}

static PlayState toState(const char* s) {
  if (strcmp(s, "play") == 0) return PlayState::Playing;
  if (strcmp(s, "pause") == 0) return PlayState::Paused;
  if (strcmp(s, "stop") == 0) return PlayState::Stopped;
  return PlayState::Unknown;
}

bool heosParse(const char* jsonLine, HeosMsg& out) {
  out = HeosMsg();

  JsonDocument filter;
  filter["heos"] = true;
  filter["payload"] = true;  // a player list, or the now-playing object

  JsonDocument doc;
  if (deserializeJson(doc, jsonLine, DeserializationOption::Filter(filter))) return false;

  const char* command = doc["heos"]["command"] | "";
  const char* result = doc["heos"]["result"] | "";
  const char* message = doc["heos"]["message"] | "";

  char buf[24];
  if (field(message, "pid", buf, sizeof(buf))) out.pid = static_cast<int32_t>(strtol(buf, nullptr, 10));

  if (strcmp(result, "fail") == 0) {
    // Only a failed playback command is worth reading the state back for.
    // Reporting every failure would let a failing state query re-trigger itself.
    if (strcmp(command, "player/set_play_state") == 0 || strcmp(command, "player/play_next") == 0) {
      out.kind = HeosMsg::Failed;
    }
    return true;
  }

  if (strcmp(command, "player/get_players") == 0) {
    JsonArrayConst players = doc["payload"].as<JsonArrayConst>();
    if (!players.isNull() && players.size() > 0 && players[0]["pid"].is<int32_t>()) {
      out.kind = HeosMsg::Players;
      out.pid = players[0]["pid"].as<int32_t>();
    }
    return true;
  }

  if (strcmp(command, "event/player_now_playing_changed") == 0) {
    out.kind = HeosMsg::NowPlayingChanged;
    return true;
  }

  if (strcmp(command, "player/get_now_playing_media") == 0) {
    out.kind = HeosMsg::NowPlaying;
    JsonObjectConst media = doc["payload"].as<JsonObjectConst>();
    const char* song = media["song"] | "";
    const char* artist = media["artist"] | "";
    const char* station = media["station"] | "";
    char full[320];
    if (*song && *artist) {
      snprintf(full, sizeof(full), "%s - %s", song, artist);
    } else {
      snprintf(full, sizeof(full), "%s", *song ? song : *station ? station : artist);
    }
    // snprintf may itself have cut mid-character; utf8Copy only trims further.
    utf8Copy(out.title, sizeof(out.title), full);
    return true;
  }

  bool reply = strcmp(command, "player/get_play_state") == 0;
  bool event = strcmp(command, "event/player_state_changed") == 0;
  if ((reply || event) && field(message, "state", buf, sizeof(buf))) {
    PlayState s = toState(buf);
    if (s != PlayState::Unknown) {
      out.kind = reply ? HeosMsg::PlayStateReply : HeosMsg::PlayStateEvent;
      out.state = s;
    }
  }
  return true;
}

static size_t emit(char* out, size_t n, const char* fmt, ...) {
  va_list args;
  va_start(args, fmt);
  int len = vsnprintf(out, n, fmt, args);
  va_end(args);
  if (len < 0 || static_cast<size_t>(len) >= n) {
    if (n > 0) out[0] = '\0';
    return 0;
  }
  return static_cast<size_t>(len);
}

size_t heosCmdGetPlayers(char* out, size_t n) { return emit(out, n, "heos://player/get_players"); }

size_t heosCmdRegisterEvents(char* out, size_t n) {
  return emit(out, n, "heos://system/register_for_change_events?enable=on");
}

size_t heosCmdHeartBeat(char* out, size_t n) { return emit(out, n, "heos://system/heart_beat"); }

size_t heosCmdGetPlayState(int32_t pid, char* out, size_t n) {
  return emit(out, n, "heos://player/get_play_state?pid=%ld", static_cast<long>(pid));
}

size_t heosCmdSetPlayState(int32_t pid, bool play, char* out, size_t n) {
  return emit(out, n, "heos://player/set_play_state?pid=%ld&state=%s", static_cast<long>(pid),
              play ? "play" : "pause");
}

size_t heosCmdPlayNext(int32_t pid, char* out, size_t n) {
  return emit(out, n, "heos://player/play_next?pid=%ld", static_cast<long>(pid));
}

size_t heosCmdGetNowPlaying(int32_t pid, char* out, size_t n) {
  return emit(out, n, "heos://player/get_now_playing_media?pid=%ld", static_cast<long>(pid));
}
