#pragma once

#include <stddef.h>
#include <stdint.h>

// Spotify Web API client. Runs in its own task; every call here returns at once.
// The account link (client id, secret, refresh token) is baked in from .env.

enum class SpotifyState : uint8_t {
  NotConfigured,  // no Spotify settings in .env
  Idle,           // nothing loaded yet
  Loading,        // fetching the playlists, with nothing saved to show yet
  Ready,          // playlists available
  Starting,       // asked Spotify to play one
  Started,        // it is playing: the page can close
  Failed,         // see spotifyMessage()
};

void spotifyBegin();

void spotifyLoadPlaylists();     // refresh the list in the background; the saved one stays usable
void spotifyPlay(size_t index);  // play the playlist at this position in the current list

// The page has dealt with a Started or Failed result: back to Ready if there is a list.
void spotifyAcknowledge();

SpotifyState spotifyState();
const char* spotifyMessage();    // why it failed, in words for the screen
uint32_t spotifyGeneration();    // goes up whenever state or list changes

// Goes up only when the list's contents or order really change, so the screen
// can keep showing (and scrolling) the saved list while a refresh runs.
uint32_t spotifyListVersion();

// The list, recently played first. Copy out under the hood: safe from the UI task.
size_t spotifyCount();
bool spotifyName(size_t index, char* out, size_t n);
