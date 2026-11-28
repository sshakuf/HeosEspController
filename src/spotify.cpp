#ifndef BRINGUP_SCREEN
#include "spotify.h"

#include <atomic>

#include <Arduino.h>
#include <HTTPClient.h>
#include <LittleFS.h>
#include <NetworkClientSecure.h>
#include <Preferences.h>

#include "env_config.h"
#include "net.h"
#include "spotify_protocol.h"

// Root certificates built into the ESP32 core, so Spotify's HTTPS is verified.
extern const uint8_t rootCaBundleStart[] asm("_binary_x509_crt_bundle_start");
extern const uint8_t rootCaBundleEnd[] asm("_binary_x509_crt_bundle_end");

static const size_t MAX_PLAYLISTS = 200;
static const char CACHE_PATH[] = "/playlists.bin";
static const uint32_t CACHE_MAGIC = 0x314C5053;  // "SPL1"; change when SpotifyPlaylist changes
static const char TOKEN_URL[] = "https://accounts.spotify.com/api/token";
static const char API_URL[] = "https://api.spotify.com/v1";

struct Job {
  enum Kind : uint8_t { Load, Play } kind;
  uint16_t index;
};

static QueueHandle_t jobs;
static SemaphoreHandle_t lock;                 // guards list, count
static SpotifyPlaylist* list = nullptr;        // in PSRAM
static size_t count = 0;
static std::atomic<uint8_t> state{static_cast<uint8_t>(SpotifyState::NotConfigured)};
static std::atomic<const char*> message{""};   // always a string literal
static std::atomic<uint32_t> generation{0};
static std::atomic<uint32_t> listVersion{0};
static bool storageOk = false;

// Task-only state.
static char accessToken[1024] = "";
static uint32_t tokenExpiresAt = 0;  // millis
static char refreshToken[256] = "";
static RecentList recent;
static Preferences prefs;

static void setState(SpotifyState s, const char* why = "") {
  message.store(why);
  state.store(static_cast<uint8_t>(s));
  generation.fetch_add(1);
}

static bool configured() {
  return SPOTIFY_CLIENT_ID[0] && SPOTIFY_CLIENT_SECRET[0] && SPOTIFY_REFRESH_TOKEN[0];
}

static void secure(NetworkClientSecure& client) {
  client.setCACertBundle(rootCaBundleStart, rootCaBundleEnd - rootCaBundleStart);
  client.setTimeout(10);  // seconds
}

// Trades the refresh token for an access token when the current one is missing or about to expire.
static bool ensureToken() {
  if (accessToken[0] && static_cast<int32_t>(tokenExpiresAt - millis()) > 60000) return true;

  NetworkClientSecure client;
  secure(client);
  HTTPClient http;
  if (!http.begin(client, TOKEN_URL)) return false;
  http.setAuthorization(SPOTIFY_CLIENT_ID, SPOTIFY_CLIENT_SECRET);
  http.addHeader("Content-Type", "application/x-www-form-urlencoded");
  int code = http.POST(String("grant_type=refresh_token&refresh_token=") + refreshToken);
  String body = http.getString();
  http.end();
  if (code != 200) {
    Serial.printf("spotify: token request failed, http %d\n", code);
    accessToken[0] = '\0';
    return false;
  }

  uint32_t expiresIn = 0;
  char rotated[sizeof(refreshToken)];
  if (!spotifyParseToken(body.c_str(), accessToken, sizeof(accessToken), expiresIn, rotated, sizeof(rotated))) {
    accessToken[0] = '\0';
    return false;
  }
  tokenExpiresAt = millis() + expiresIn * 1000;
  if (rotated[0] && strcmp(rotated, refreshToken) != 0) {
    // Spotify replaced the refresh token: the old one may stop working, so keep the new one.
    strlcpy(refreshToken, rotated, sizeof(refreshToken));
    prefs.putString("refresh", refreshToken);
  }
  return true;
}

static void authorize(HTTPClient& http) { http.addHeader("Authorization", String("Bearer ") + accessToken); }

// The list is kept in flash so it is on screen at once after a restart.
static void saveCache(const SpotifyPlaylist* items, size_t n) {
  if (!storageOk) return;
  File f = LittleFS.open(CACHE_PATH, "w");
  if (!f) return;
  uint32_t header[3] = {CACHE_MAGIC, static_cast<uint32_t>(sizeof(SpotifyPlaylist)), static_cast<uint32_t>(n)};
  bool ok = f.write(reinterpret_cast<const uint8_t*>(header), sizeof(header)) == sizeof(header) &&
            f.write(reinterpret_cast<const uint8_t*>(items), n * sizeof(SpotifyPlaylist)) == n * sizeof(SpotifyPlaylist);
  f.close();
  if (!ok) LittleFS.remove(CACHE_PATH);  // never leave half a list behind
}

static void loadCache() {
  if (!storageOk) return;
  File f = LittleFS.open(CACHE_PATH, "r");
  if (!f) return;
  uint32_t header[3] = {0, 0, 0};
  bool ok = f.read(reinterpret_cast<uint8_t*>(header), sizeof(header)) == sizeof(header) &&
            header[0] == CACHE_MAGIC && header[1] == sizeof(SpotifyPlaylist) && header[2] > 0 &&
            header[2] <= MAX_PLAYLISTS;
  SpotifyPlaylist* cached = nullptr;
  if (ok) {
    size_t bytes = header[2] * sizeof(SpotifyPlaylist);
    cached = static_cast<SpotifyPlaylist*>(ps_calloc(MAX_PLAYLISTS, sizeof(SpotifyPlaylist)));
    ok = cached && f.read(reinterpret_cast<uint8_t*>(cached), bytes) == bytes;
  }
  f.close();
  if (!ok) {
    free(cached);
    return;
  }
  for (size_t i = 0; i < header[2]; ++i) {  // a damaged file must not yield unterminated strings
    cached[i].name[sizeof(cached[i].name) - 1] = '\0';
    cached[i].id[sizeof(cached[i].id) - 1] = '\0';
  }
  recentOrder(cached, header[2], recent);
  xSemaphoreTake(lock, portMAX_DELAY);
  list = cached;
  count = header[2];
  xSemaphoreGive(lock);
  listVersion.fetch_add(1);
  Serial.printf("spotify: %u playlists from the saved list\n", static_cast<unsigned>(header[2]));
}

// 0 = ok, otherwise a message for the screen.
static const char* loadPlaylists() {
  if (!ensureToken()) return "Spotify login failed.\nRun the login again.";

  // Zeroed, so two lists with the same contents are byte-for-byte equal.
  SpotifyPlaylist* fresh = static_cast<SpotifyPlaylist*>(ps_calloc(MAX_PLAYLISTS, sizeof(SpotifyPlaylist)));
  if (!fresh) return "Out of memory";
  size_t found = 0;
  bool more = true;
  const char* error = nullptr;

  while (more && !error) {
    NetworkClientSecure client;
    secure(client);
    HTTPClient http;
    String url = String(API_URL) + "/me/playlists?limit=50&offset=" + found;
    if (!http.begin(client, url)) {
      error = "Could not reach Spotify";
      break;
    }
    authorize(http);
    int code = http.GET();
    if (code == 200) {
      size_t before = found;
      // A page of 50 can be over 100 KB; with PSRAM that fits, and reading it
      // whole lets HTTPClient undo the chunked encoding for us.
      String body = http.getString();
      const char* text = body.c_str();
      if (!spotifyParsePlaylistPage(text, fresh, MAX_PLAYLISTS, found, more)) {
        Serial.printf("spotify: could not parse a playlist page of %u bytes\n", body.length());
        error = "Spotify sent something\nunexpected";
      } else if (found == before) {
        more = false;  // an empty page: stop rather than ask for the same offset forever
      }
    } else {
      Serial.printf("spotify: playlists failed, http %d\n", code);
      if (code == 401) accessToken[0] = '\0';
      error = code < 0 ? "Could not reach Spotify" : "Spotify refused the request";
    }
    http.end();
  }

  // Only a complete fetch replaces the list: a partial one would drop playlists.
  if (error) {
    free(fresh);
    return error;
  }
  recentOrder(fresh, found, recent);
  xSemaphoreTake(lock, portMAX_DELAY);
  bool changed = found != count || !list || memcmp(list, fresh, found * sizeof(SpotifyPlaylist)) != 0;
  SpotifyPlaylist* old = list;
  if (changed) {
    list = fresh;
    count = found;
  }
  xSemaphoreGive(lock);
  if (changed) {
    free(old);
    saveCache(fresh, found);
    listVersion.fetch_add(1);
  } else {
    free(fresh);
  }
  Serial.printf("spotify: %u playlists fetched, %s\n", static_cast<unsigned>(found), changed ? "list updated" : "no change");
  return nullptr;
}

static const char* play(size_t index) {
  char playlistId[40];
  xSemaphoreTake(lock, portMAX_DELAY);
  bool valid = index < count;
  if (valid) strlcpy(playlistId, list[index].id, sizeof(playlistId));
  xSemaphoreGive(lock);
  if (!valid) return "That playlist is gone";
  if (!ensureToken()) return "Spotify login failed.\nRun the login again.";

  char deviceId[80];
  {
    NetworkClientSecure client;
    secure(client);
    HTTPClient http;
    if (!http.begin(client, String(API_URL) + "/me/player/devices")) return "Could not reach Spotify";
    authorize(http);
    int code = http.GET();
    String body = http.getString();
    http.end();
    if (code != 200) {
      if (code == 401) accessToken[0] = '\0';
      return code < 0 ? "Could not reach Spotify" : "Spotify refused the request";
    }
    if (!spotifyPickDevice(body.c_str(), SPOTIFY_DEVICE_NAME, deviceId, sizeof(deviceId))) {
      return "Spotify cannot see\nthe receiver right now";
    }
  }

  char body[96];
  if (!spotifyPlayBody(playlistId, body, sizeof(body))) return "That playlist is gone";
  NetworkClientSecure client;
  secure(client);
  HTTPClient http;
  if (!http.begin(client, String(API_URL) + "/me/player/play?device_id=" + deviceId)) return "Could not reach Spotify";
  authorize(http);
  http.addHeader("Content-Type", "application/json");
  int code = http.PUT(String(body));
  http.end();
  if (code < 200 || code >= 300) {
    Serial.printf("spotify: play failed, http %d\n", code);
    if (code == 401) accessToken[0] = '\0';
    return code < 0 ? "Could not reach Spotify" : "Spotify would not start it";
  }

  // Remember it, and move it to the top of the list for next time.
  recentTouch(recent, playlistId);
  char text[RECENT_TEXT_MAX];
  if (recentSave(recent, text, sizeof(text))) prefs.putString("recent", text);
  xSemaphoreTake(lock, portMAX_DELAY);
  recentOrder(list, count, recent);
  xSemaphoreGive(lock);
  saveCache(list, count);  // only this task ever replaces `list`, so reading it here is safe
  listVersion.fetch_add(1);
  return nullptr;
}

static void spotifyTask(void*) {
  prefs.begin("spotify", false);
  // A rotated refresh token is kept in flash, but only for the login it came
  // from: a new login in .env (a new firmware) replaces it.
  if (prefs.getString("seed", "") == SPOTIFY_REFRESH_TOKEN) {
    strlcpy(refreshToken, prefs.getString("refresh", SPOTIFY_REFRESH_TOKEN).c_str(), sizeof(refreshToken));
  } else {
    strlcpy(refreshToken, SPOTIFY_REFRESH_TOKEN, sizeof(refreshToken));
    prefs.putString("seed", SPOTIFY_REFRESH_TOKEN);
    prefs.remove("refresh");
  }
  recentLoad(recent, prefs.getString("recent", "").c_str());

  storageOk = LittleFS.begin(true);  // formats the storage partition the first time
  if (!storageOk) Serial.println("spotify: no storage, the playlist list will not be saved");
  loadCache();
  if (spotifyCount() > 0) setState(SpotifyState::Ready);
  spotifyLoadPlaylists();  // and bring it up to date once Wi-Fi is there

  for (;;) {
    Job job;
    if (xQueueReceive(jobs, &job, portMAX_DELAY) != pdTRUE) continue;
    if (job.kind == Job::Load) {
      // A refresh runs quietly behind a saved list; only an empty page shows progress or errors.
      bool haveList = spotifyCount() > 0;
      if (!haveList) setState(SpotifyState::Loading);
      for (int i = 0; i < 120 && !netUp(); ++i) vTaskDelay(pdMS_TO_TICKS(250));  // right after boot Wi-Fi may not be up yet
      const char* error = netUp() ? loadPlaylists() : "No Wi-Fi";
      if (!error || spotifyCount() > 0) {
        if (error) Serial.printf("spotify: refresh failed (%s), keeping the saved list\n", error);
        if (spotifyState() != SpotifyState::Ready) setState(SpotifyState::Ready);
      } else {
        setState(SpotifyState::Failed, error);
      }
    } else if (!netUp()) {
      setState(SpotifyState::Failed, "No Wi-Fi");
    } else {
      setState(SpotifyState::Starting);
      const char* error = play(job.index);
      if (error) {
        setState(SpotifyState::Failed, error);
      } else {
        setState(SpotifyState::Started);
      }
    }
  }
}

void spotifyBegin() {
  lock = xSemaphoreCreateMutex();
  jobs = xQueueCreate(4, sizeof(Job));
  if (!configured()) {
    setState(SpotifyState::NotConfigured, "Spotify is not set up.\nSee README.");
    return;
  }
  setState(SpotifyState::Idle);
  // Idle priority on purpose: Arduino's HTTP client busy-waits while a large
  // reply downloads, and at any higher priority that starves the idle task for
  // long enough (>5 s) that the watchdog resets the board.
  xTaskCreatePinnedToCore(spotifyTask, "spotify", 16384, nullptr, tskIDLE_PRIORITY, nullptr, 0);
}

void spotifyLoadPlaylists() {
  if (!configured()) return;
  Job job{Job::Load, 0};
  xQueueSend(jobs, &job, 0);
}

void spotifyPlay(size_t index) {
  if (!configured()) return;
  Job job{Job::Play, static_cast<uint16_t>(index)};
  xQueueSend(jobs, &job, 0);
}

void spotifyAcknowledge() {
  SpotifyState s = spotifyState();
  if ((s == SpotifyState::Started || s == SpotifyState::Failed) && spotifyCount() > 0) setState(SpotifyState::Ready);
}

SpotifyState spotifyState() { return static_cast<SpotifyState>(state.load()); }
const char* spotifyMessage() { return message.load(); }
uint32_t spotifyGeneration() { return generation.load(); }
uint32_t spotifyListVersion() { return listVersion.load(); }

size_t spotifyCount() {
  xSemaphoreTake(lock, portMAX_DELAY);
  size_t n = count;
  xSemaphoreGive(lock);
  return n;
}

bool spotifyName(size_t index, char* out, size_t n) {
  xSemaphoreTake(lock, portMAX_DELAY);
  bool ok = index < count;
  if (ok) strlcpy(out, list[index].name, n);
  xSemaphoreGive(lock);
  return ok;
}
#endif  // BRINGUP_SCREEN
