#pragma once

// Debug console on the USB serial port. Same keys as tools/remote.py:
// 1/2 toggle zones, u/j Main louder/quieter, i/k Zone 2 louder/quieter,
// p play/pause, > next track, s print state, l load Spotify playlists,
// y play the first playlist in the list, b battery/power status, z sleep now. Also prints the state whenever it changes.
void consoleLoop();
