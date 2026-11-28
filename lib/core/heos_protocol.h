#pragma once

#include <stddef.h>
#include <stdint.h>

// HEOS CLI protocol (TCP 1255): "heos://group/command?args\r\n" out,
// one JSON object per "\r\n"-terminated line back (replies and events).

enum class PlayState : uint8_t { Unknown, Playing, Paused, Stopped };

struct HeosMsg {
  // Failed: a playback command (play/pause, next) was rejected.
  // NowPlaying: reply carrying the title. NowPlayingChanged: event, ask for the title again.
  enum Kind : uint8_t { Other, Players, PlayStateReply, PlayStateEvent, Failed, NowPlaying, NowPlayingChanged } kind = Other;
  int32_t pid = 0;                       // Players: the first player; otherwise the pid in the message
  PlayState state = PlayState::Unknown;  // PlayStateReply, PlayStateEvent
  char title[128] = "";                  // NowPlaying: "song - artist", or the station; "" if nothing
};

// false if the line is not valid JSON. Valid lines we do not care about are Other.
bool heosParse(const char* jsonLine, HeosMsg& out);

// Each writes "heos://..." with no trailing "\r\n" and returns its length, 0 if it does not fit.
size_t heosCmdGetPlayers(char* out, size_t n);
size_t heosCmdRegisterEvents(char* out, size_t n);
size_t heosCmdHeartBeat(char* out, size_t n);
size_t heosCmdGetPlayState(int32_t pid, char* out, size_t n);
size_t heosCmdSetPlayState(int32_t pid, bool play, char* out, size_t n);
size_t heosCmdPlayNext(int32_t pid, char* out, size_t n);
size_t heosCmdGetNowPlaying(int32_t pid, char* out, size_t n);
