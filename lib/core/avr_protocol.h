#pragma once

#include <stddef.h>
#include <stdint.h>

// Denon/Marantz receiver control protocol (TCP 23): ASCII lines ended by '\r'.

enum class Zone : uint8_t { Main = 0, Zone2 = 1 };

struct AvrUpdate {
  enum Kind : uint8_t { None, Power, Volume, Mute, MaxVolume, Standby } kind = None;  // Standby: whole receiver off
  Zone zone = Zone::Main;
  bool on = false;    // Power, Mute
  uint8_t level = 0;  // Volume, MaxVolume: whole steps, a half step is dropped
};

// One status line (without the '\r') -> what it says. Lines that are not
// zone power, volume, mute or volume maximum come back as None.
AvrUpdate avrParseLine(const char* line);

// Each writes a NUL-terminated command WITHOUT the trailing '\r' and returns
// its length, or 0 if it does not fit or the level is off the receiver's scale.
size_t avrPowerCmd(Zone z, bool on, char* out, size_t n);
size_t avrVolumeCmd(Zone z, uint8_t level, char* out, size_t n);
// Selects the HEOS / network source for a zone: "SINET" or "Z2NET".
size_t avrHeosSourceCmd(Zone z, char* out, size_t n);

constexpr uint8_t AVR_MAX_LEVEL = 98;

extern const char* const AVR_QUERIES[];
extern const size_t AVR_QUERY_COUNT;
