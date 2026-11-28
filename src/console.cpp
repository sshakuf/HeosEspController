#ifndef BRINGUP_SCREEN
#include "console.h"

#include <Arduino.h>

#include "board.h"
#include "receiver.h"
#include "spotify.h"

static void printState() {
  static const char* LINKS[] = {"no wifi", "searching", "connecting", "ready", "NOT ANSWERING"};
  static const char* PLAY[] = {"unknown", "playing", "paused", "stopped"};
  Model m = receiverSnapshot();
  Serial.printf("link=%s heos=%d play=%s max=%d", LINKS[static_cast<int>(receiverLink())], m.heosLink,
                PLAY[static_cast<int>(m.play)], m.receiverMax);
  for (int z = 0; z < 2; ++z) {
    const ZoneState& s = m.zone[z];
    Serial.printf(" | %s %s vol=%d%s", z == 0 ? "main" : "z2", !s.known ? "?" : (s.on ? "ON" : "OFF"),
                  s.volume, s.muted ? " muted" : "");
  }
  Serial.printf(" | title=%s\n", m.title);
}

static void nudge(Zone z, int step) {
  Model m = receiverSnapshot();
  Command c{Command::SetVolume, z, false,
            static_cast<uint8_t>(max(0, m.zone[static_cast<int>(z)].volume + step))};
  receiverSend(c);
  receiverSend(Command{Command::DragEnd, z, false, 0});
}

static void togglePower(Zone z) {
  Model m = receiverSnapshot();
  const ZoneState& s = m.zone[static_cast<int>(z)];
  if (s.known) receiverSend(Command{Command::SetPower, z, !s.on, 0});
}

void consoleLoop() {
  static uint32_t seen = 0xFFFFFFFF;
  uint32_t gen = receiverGeneration();
  if (gen != seen) {
    seen = gen;
    printState();
  }
  static uint32_t seenSpotify = 0xFFFFFFFF;
  uint32_t spotifyGen = spotifyGeneration();
  if (spotifyGen != seenSpotify) {
    seenSpotify = spotifyGen;
    static const char* STATES[] = {"not configured", "idle", "loading", "ready", "starting", "started", "failed"};
    char first[64] = "";
    spotifyName(0, first, sizeof(first));
    Serial.printf("spotify=%s count=%u first=\"%s\" %s\n", STATES[static_cast<int>(spotifyState())],
                  static_cast<unsigned>(spotifyCount()), first, spotifyMessage());
  }
  while (Serial.available() > 0) {
    switch (Serial.read()) {
      case '1': togglePower(Zone::Main); break;
      case '2': togglePower(Zone::Zone2); break;
      case 'u': nudge(Zone::Main, +1); break;
      case 'j': nudge(Zone::Main, -1); break;
      case 'i': nudge(Zone::Zone2, +1); break;
      case 'k': nudge(Zone::Zone2, -1); break;
      case 'p': receiverSend(Command{Command::TogglePlay, Zone::Main, false, 0}); break;
      case '>':
      case '.': receiverSend(Command{Command::NextTrack, Zone::Main, false, 0}); break;
      case 'z':
        receiverShutdown();
        boardDeepSleep();
        break;
      case 'b': Serial.printf("battery=%d%% charging=%d usb=%d woke_from_sleep=%d\n", boardBatteryPercent(), boardBatteryCharging(), boardOnUsbPower(), boardWokeFromSleep()); break;
      case 'l': spotifyLoadPlaylists(); break;
      case 'y': spotifyPlay(0); break;
      case 's': printState(); break;
      default: break;
    }
  }
}
#endif  // BRINGUP_SCREEN
