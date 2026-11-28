#include "receiver.h"

#include <atomic>

#include <Arduino.h>
#include <Preferences.h>
#include <WiFi.h>

#include "discovery.h"
#include "env_config.h"
#include "line_buffer.h"
#include "net.h"

static const uint16_t AVR_PORT = 23;
static const uint16_t HEOS_PORT = 1255;
static const uint32_t CONNECT_TIMEOUT_MS = 3000;
static const uint32_t RETRY_MS = 2000;           // between connection attempts
static const uint32_t HEOS_RETRY_MS = 15000;     // playback is optional: do not let it hold up the control port
static const uint32_t REDISCOVER_MS = 10000;     // between searches when nothing answers
static const uint32_t REDISCOVER_FAST_MS = 2000; // ...but the first few retries come quickly
static const int FAST_SEARCHES = 4;
static const uint32_t AVR_SPACING_MS = 60;       // the receiver drops commands sent back to back
static const uint32_t VOLUME_INTERVAL_MS = 200;  // about 5 volume commands a second while dragging
static const uint32_t CONFIRM_TIMEOUT_MS = 3000; // a command with no matching status by then is re-queried
static const uint32_t POWER_SETTLE_MS = 1500;    // a zone takes a moment to report after power on
static const uint32_t KEEPALIVE_MS = 5000;
static const uint32_t SILENCE_TIMEOUT_MS = 12000;  // nothing received for this long = dead connection
static const int MAX_CONNECT_FAILS = 3;
static const uint32_t ANSWER_WITHIN_MS = 4000;     // a healthy receiver answers the first queries well inside this
static const uint32_t SILENT_RETRY_MS = 30000;     // do not hammer a receiver that is not answering

static QueueHandle_t commands;
static SemaphoreHandle_t lock;
static Model model;                       // guarded by `lock`
static std::atomic<uint32_t> generation{0};
static std::atomic<uint8_t> linkState{static_cast<uint8_t>(Link::NoWifi)};

// Everything below is touched only by the receiver task.
static WiFiClient avr, heos;
static LineBuffer<64> avrLines("\r");
static LineBuffer<2048> heosLines("\r\n");
static IPAddress receiverIp;
static bool haveIp = false;
static int connectFails = 0;
static uint32_t lastAvrTry = 0, lastHeosTry = 0, lastSearch = 0;
static uint32_t lastAvrRx = 0, lastHeosRx = 0, lastAvrKeepalive = 0, lastHeosKeepalive = 0;
static bool everTried = false, everSearched = false;
static int searches = 0;
static Preferences settings;  // remembers the receiver's address between starts

static char outbox[16][8];  // pending control-port commands
static uint8_t outHead = 0, outCount = 0;
static uint32_t lastAvrSend = 0;

static RateLimiter limiter[2] = {RateLimiter(VOLUME_INTERVAL_MS), RateLimiter(VOLUME_INTERVAL_MS)};
static bool awaiting[2] = {false, false};  // a power/volume command is unconfirmed
static uint32_t awaitDeadline[2] = {0, 0};
static uint32_t awaitSince[2] = {0, 0};
static bool offPending[2] = {false, false};
// Main was switched on from the remote: once the receiver reports it on,
// select the HEOS source so what the remote controls is what is heard.
static bool sourcePending = false;
static uint32_t sourcePendingUntil = 0;  // we asked for power off: no volume until the receiver answers
static bool requeryDue = false;
static uint32_t requeryAt = 0;
static bool avrAnswered = false;   // something has been received on this control connection
static bool avrSilent = false;     // the last control connection never answered
static uint32_t avrConnectedAt = 0;
static std::atomic<bool> shutdownRequested{false}, shutdownDone{false};
static int32_t pid = 0;
static bool havePid = false;

static void bump() { generation.fetch_add(1); }

static void setLink(Link l) {
  if (linkState.exchange(static_cast<uint8_t>(l)) != static_cast<uint8_t>(l)) bump();
}

template <typename F>
static void withModel(F f) {
  xSemaphoreTake(lock, portMAX_DELAY);
  bool changed = f(model);
  xSemaphoreGive(lock);
  if (changed) bump();
}

static void enqueueAvr(const char* cmd) {
  if (outCount == 16) return;  // only possible if the receiver has stopped reading
  uint8_t slot = (outHead + outCount) % 16;
  strlcpy(outbox[slot], cmd, sizeof(outbox[slot]));
  ++outCount;
}

static void enqueueQueries() {
  for (size_t i = 0; i < AVR_QUERY_COUNT; ++i) enqueueAvr(AVR_QUERIES[i]);
}

static void sendHeos(const char* cmd) {
  if (!heos.connected()) return;
  heos.print(cmd);
  heos.print("\r\n");
}

static void expectConfirmation(Zone z, uint32_t now) {
  awaiting[static_cast<int>(z)] = true;
  awaitDeadline[static_cast<int>(z)] = now + CONFIRM_TIMEOUT_MS;
  awaitSince[static_cast<int>(z)] = now;
}

static void onAvrLine(const char* line) {
  AvrUpdate u = avrParseLine(line);
  if (u.kind == AvrUpdate::None) return;
  if (u.kind == AvrUpdate::Power || u.kind == AvrUpdate::Volume) {
    awaiting[static_cast<int>(u.zone)] = false;
  }
  if (u.kind == AvrUpdate::Power && u.zone == Zone::Main && sourcePending) {
    if (u.on && static_cast<int32_t>(millis() - sourcePendingUntil) < 0) {
      char cmd[8];
      if (avrHeosSourceCmd(Zone::Main, cmd, sizeof(cmd))) enqueueAvr(cmd);
      sourcePending = false;
    } else if (!u.on) {
      // still off: the on command has not taken effect yet, keep waiting
    }
  }
  if (u.kind == AvrUpdate::Power) {
    offPending[static_cast<int>(u.zone)] = false;
    if (!u.on) limiter[static_cast<int>(u.zone)].cancel();
  }
  if (u.kind == AvrUpdate::Standby) {
    for (int z = 0; z < 2; ++z) {
      offPending[z] = awaiting[z] = false;
      limiter[z].cancel();
    }
  }
  withModel([&](Model& m) { return modelApply(m, u); });
}

static void onHeosLine(const char* line) {
  HeosMsg msg;
  if (!heosParse(line, msg)) return;
  char cmd[96];
  switch (msg.kind) {
    case HeosMsg::Players:
      pid = msg.pid;
      havePid = true;
      if (heosCmdGetPlayState(pid, cmd, sizeof(cmd))) sendHeos(cmd);
      if (heosCmdGetNowPlaying(pid, cmd, sizeof(cmd))) sendHeos(cmd);
      break;
    case HeosMsg::NowPlayingChanged:
      if (havePid && msg.pid == pid && heosCmdGetNowPlaying(pid, cmd, sizeof(cmd))) sendHeos(cmd);
      break;
    case HeosMsg::NowPlaying:
      if (havePid && msg.pid == pid) {
        withModel([&](Model& m) {
          bool changed = strcmp(m.title, msg.title) != 0;
          strlcpy(m.title, msg.title, sizeof(m.title));
          return changed;
        });
      }
      break;
    case HeosMsg::PlayStateReply:
    case HeosMsg::PlayStateEvent:
      if (havePid && msg.pid == pid) {
        withModel([&](Model& m) {
          bool changed = m.play != msg.state;
          m.play = msg.state;
          return changed;
        });
      }
      break;
    case HeosMsg::Failed:
      // Whatever we asked for did not happen: read the real state back and redraw.
      if (havePid && heosCmdGetPlayState(pid, cmd, sizeof(cmd))) sendHeos(cmd);
      bump();
      break;
    case HeosMsg::Other:
      break;
  }
}

static void dropAvr() {
  avr.stop();
  outCount = 0;
  awaiting[0] = awaiting[1] = false;
  offPending[0] = offPending[1] = false;
  sourcePending = false;
  requeryDue = false;
  limiter[0].cancel();
  limiter[1].cancel();
  withModel([](Model& m) {
    bool changed = m.avrLink || m.zone[0].known || m.zone[1].known;
    m.avrLink = false;
    m.zone[0].known = m.zone[1].known = false;  // do not show stale state after a reconnect
    return changed;
  });
}

static void dropHeos() {
  heos.stop();
  havePid = false;
  withModel([](Model& m) {
    bool changed = m.heosLink || m.play != PlayState::Unknown || m.title[0];
    m.heosLink = false;
    m.play = PlayState::Unknown;
    m.title[0] = '\0';
    return changed;
  });
}

static void connectionFailed() {
  if (++connectFails >= MAX_CONNECT_FAILS) {
    haveIp = false;  // the receiver may have a new address: search again
    connectFails = 0;
  }
}

static void serviceAvr(uint32_t now) {
  if (!avr.connected()) {
    bool wasUp = false;
    xSemaphoreTake(lock, portMAX_DELAY);
    wasUp = model.avrLink;
    xSemaphoreGive(lock);
    if (wasUp) dropAvr();
    if (everTried && now - lastAvrTry < (avrSilent ? SILENT_RETRY_MS : RETRY_MS)) return;
    lastAvrTry = now;
    everTried = true;
    if (!avr.connect(receiverIp, AVR_PORT, CONNECT_TIMEOUT_MS)) {
      avr.stop();
      connectionFailed();
      return;
    }
    avr.setNoDelay(true);
    avrLines.reset();
    connectFails = 0;
    avrAnswered = false;
    avrConnectedAt = millis();
    lastAvrRx = lastAvrKeepalive = millis();
    withModel([](Model& m) {
      m.avrLink = true;
      return true;
    });
    enqueueQueries();
    return;
  }

  char buf[128];
  while (avr.available() > 0) {
    int n = avr.read(reinterpret_cast<uint8_t*>(buf), sizeof(buf));
    if (n <= 0) break;
    lastAvrRx = now;
    avrAnswered = true;
    avrSilent = false;
    avrLines.feed(buf, static_cast<size_t>(n), onAvrLine);
  }

  for (int z = 0; z < 2; ++z) {
    if (awaiting[z] && static_cast<int32_t>(now - awaitDeadline[z]) >= 0) {
      awaiting[z] = false;
      offPending[z] = false;
      if (static_cast<int32_t>(lastAvrRx - awaitSince[z]) < 0) {
        dropAvr();  // not one byte since the command went out: the connection is dead
        return;
      }
      enqueueQueries();
      bump();  // the control snaps back to what the model says
    }
  }
  if (requeryDue && static_cast<int32_t>(now - requeryAt) >= 0) {
    requeryDue = false;
    enqueueQueries();
  }
  if (now - lastAvrKeepalive >= KEEPALIVE_MS) {
    lastAvrKeepalive = now;
    enqueueAvr("PW?");
  }
  if (now - lastAvrRx >= SILENCE_TIMEOUT_MS) {
    if (!avrAnswered) avrSilent = true;  // connected, asked, heard nothing at all
    dropAvr();
    return;
  }

  // A resting finger: release the value that was waiting for its turn.
  for (int z = 0; z < 2; ++z) {
    uint8_t due = 0, level = 0;
    char cmd[8];
    if (!limiter[z].poll(now, due)) continue;
    Model snapshot = receiverSnapshot();
    Zone zone = static_cast<Zone>(z);
    if (offPending[z] || !volumeRequest(snapshot, zone, due, VOLUME_CAP, level)) continue;
    if (avrVolumeCmd(zone, level, cmd, sizeof(cmd))) {
      enqueueAvr(cmd);
      expectConfirmation(zone, now);
    }
  }

  if (outCount > 0 && now - lastAvrSend >= AVR_SPACING_MS) {
    // Final gate, at the moment of sending: the zone may have gone off since
    // this command was queued. Never volume for an off zone, never above the cap.
    AvrUpdate queued = avrParseLine(outbox[outHead]);
    bool blocked = !avrSendAllowed(receiverSnapshot(), outbox[outHead], VOLUME_CAP) ||
                   (queued.kind == AvrUpdate::Volume && offPending[static_cast<int>(queued.zone)]);
    if (!blocked) {
      avr.print(outbox[outHead]);
      avr.print('\r');
      lastAvrSend = now;
    }
    outHead = (outHead + 1) % 16;
    --outCount;
    return;
  }
}

static void serviceHeos(uint32_t now) {
  char cmd[96];
  if (!heos.connected()) {
    bool wasUp = false;
    xSemaphoreTake(lock, portMAX_DELAY);
    wasUp = model.heosLink;
    xSemaphoreGive(lock);
    if (wasUp) dropHeos();
    if (lastHeosTry != 0 && now - lastHeosTry < HEOS_RETRY_MS) return;
    lastHeosTry = now ? now : 1;
    if (!heos.connect(receiverIp, HEOS_PORT, CONNECT_TIMEOUT_MS)) {
      heos.stop();
      return;  // playback is optional: only the control port decides rediscovery
    }
    heos.setNoDelay(true);
    heosLines.reset();
    lastHeosRx = lastHeosKeepalive = millis();
    withModel([](Model& m) {
      m.heosLink = true;
      return true;
    });
    if (heosCmdRegisterEvents(cmd, sizeof(cmd))) sendHeos(cmd);
    if (heosCmdGetPlayers(cmd, sizeof(cmd))) sendHeos(cmd);
    return;
  }

  char buf[512];
  while (heos.available() > 0) {
    int n = heos.read(reinterpret_cast<uint8_t*>(buf), sizeof(buf));
    if (n <= 0) break;
    lastHeosRx = now;
    heosLines.feed(buf, static_cast<size_t>(n), onHeosLine);
  }

  if (now - lastHeosKeepalive >= KEEPALIVE_MS) {
    lastHeosKeepalive = now;
    if (heosCmdHeartBeat(cmd, sizeof(cmd))) sendHeos(cmd);
    if (!havePid && heosCmdGetPlayers(cmd, sizeof(cmd))) sendHeos(cmd);
  }
  if (now - lastHeosRx >= SILENCE_TIMEOUT_MS) dropHeos();
}

static void handleCommand(const Command& c, uint32_t now) {
  Model snapshot = receiverSnapshot();
  int z = static_cast<int>(c.zone);
  char cmd[96];
  uint8_t level = 0, send = 0;

  switch (c.kind) {
    case Command::SetPower:
      if (!snapshot.avrLink) return;
      if (!c.on) {
        offPending[z] = true;
        limiter[z].cancel();
      }
      if (c.zone == Zone::Main) {
        sourcePending = c.on;
        sourcePendingUntil = now + 15000;  // waking from standby can take a while
      }
      if (avrPowerCmd(c.zone, c.on, cmd, sizeof(cmd))) enqueueAvr(cmd);
      expectConfirmation(c.zone, now);
      requeryDue = true;
      requeryAt = now + POWER_SETTLE_MS;
      break;

    case Command::SetVolume:
      // Never for a zone that is off, never above the cap.
      if (!snapshot.avrLink || offPending[z] || !volumeRequest(snapshot, c.zone, c.level, VOLUME_CAP, level)) {
        limiter[z].cancel();
        return;
      }
      if (limiter[z].offer(level, now, send) && avrVolumeCmd(c.zone, send, cmd, sizeof(cmd))) {
        enqueueAvr(cmd);
        expectConfirmation(c.zone, now);
      }
      break;

    case Command::DragEnd:
      if (!limiter[z].flush(send)) return;
      if (!snapshot.avrLink || offPending[z] || !volumeRequest(snapshot, c.zone, send, VOLUME_CAP, level)) return;
      if (avrVolumeCmd(c.zone, level, cmd, sizeof(cmd))) {
        enqueueAvr(cmd);
        expectConfirmation(c.zone, now);
      }
      break;

    case Command::TogglePlay:
      if (!havePid || !snapshot.heosLink) return;
      if (heosCmdSetPlayState(pid, snapshot.play != PlayState::Playing, cmd, sizeof(cmd))) sendHeos(cmd);
      break;

    case Command::NextTrack:
      if (!havePid || !snapshot.heosLink) return;
      if (heosCmdPlayNext(pid, cmd, sizeof(cmd))) sendHeos(cmd);
      break;
  }
}

static void receiverTask(void*) {
  // Try the address that worked last time straight away; searching is the
  // fallback when it no longer answers (see connectionFailed).
  settings.begin("receiver", false);
  uint32_t saved = settings.getUInt("ip", 0);
  if (saved != 0) {
    receiverIp = IPAddress(saved);
    haveIp = true;
    Serial.printf("receiver: trying the saved address %s\n", receiverIp.toString().c_str());
  }

  for (;;) {
    if (shutdownRequested.load()) {
      avr.stop();
      heos.stop();
      shutdownDone.store(true);
      vTaskSuspend(nullptr);
    }
    uint32_t now = millis();
    Command c;

    if (!netUp()) {
      if (avr.connected() || receiverSnapshot().avrLink) dropAvr();
      if (heos.connected() || receiverSnapshot().heosLink) dropHeos();
      setLink(Link::NoWifi);
      while (xQueueReceive(commands, &c, 0) == pdTRUE) {
      }
      vTaskDelay(pdMS_TO_TICKS(250));
      continue;
    }

    if (!haveIp) {
      setLink(Link::Searching);
      if (avr.connected() || receiverSnapshot().avrLink) dropAvr();
      if (heos.connected() || receiverSnapshot().heosLink) dropHeos();
      while (xQueueReceive(commands, &c, 0) == pdTRUE) {
      }
      uint32_t wait = searches < FAST_SEARCHES ? REDISCOVER_FAST_MS : REDISCOVER_MS;
      if (!everSearched || now - lastSearch >= wait) {
        everSearched = true;
        lastSearch = now;
        ++searches;
        haveIp = discoverReceiver(receiverIp);
        if (haveIp) {
          searches = 0;
          if (settings.getUInt("ip", 0) != static_cast<uint32_t>(receiverIp)) {
            settings.putUInt("ip", static_cast<uint32_t>(receiverIp));
          }
          Serial.printf("receiver: found at %s\n", receiverIp.toString().c_str());
          everTried = false;
          lastHeosTry = 0;
        }
      }
      vTaskDelay(pdMS_TO_TICKS(100));
      continue;
    }

    serviceAvr(now);
    if (haveIp) serviceHeos(millis());
    Link state = Link::Searching;
    if (haveIp) {
      if (avr.connected() && avrAnswered) {
        state = Link::Ready;
      } else if (avrSilent || (avr.connected() && millis() - avrConnectedAt >= ANSWER_WITHIN_MS)) {
        state = Link::NotAnswering;
      } else {
        state = Link::Connecting;
      }
    }
    setLink(state);

    now = millis();
    while (xQueueReceive(commands, &c, 0) == pdTRUE) handleCommand(c, now);

    vTaskDelay(pdMS_TO_TICKS(10));
  }
}

void receiverBegin() {
  commands = xQueueCreate(32, sizeof(Command));
  lock = xSemaphoreCreateMutex();
  xTaskCreatePinnedToCore(receiverTask, "receiver", 8192, nullptr, 1, nullptr, 0);
}

void receiverShutdown() {
  if (!commands) return;
  shutdownRequested.store(true);
  for (int i = 0; i < 50 && !shutdownDone.load(); ++i) delay(10);
}

bool receiverSend(const Command& c) { return commands && xQueueSend(commands, &c, 0) == pdTRUE; }

Model receiverSnapshot() {
  xSemaphoreTake(lock, portMAX_DELAY);
  Model copy = model;
  xSemaphoreGive(lock);
  return copy;
}

Link receiverLink() { return static_cast<Link>(linkState.load()); }

uint32_t receiverGeneration() { return generation.load(); }
