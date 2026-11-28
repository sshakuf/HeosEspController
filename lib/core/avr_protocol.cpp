#include "avr_protocol.h"

#include <stdio.h>
#include <string.h>

const char* const AVR_QUERIES[] = {"ZM?", "MV?", "MU?", "Z2?", "Z2MU?"};
const size_t AVR_QUERY_COUNT = sizeof(AVR_QUERIES) / sizeof(AVR_QUERIES[0]);

static bool isDigit(char c) { return c >= '0' && c <= '9'; }

// "42" -> 42, "425" (42.5) -> 42. Anything else is not a level.
static bool parseLevel(const char* s, uint8_t& out) {
  size_t n = strlen(s);
  if (n != 2 && n != 3) return false;
  for (size_t i = 0; i < n; ++i) {
    if (!isDigit(s[i])) return false;
  }
  out = static_cast<uint8_t>((s[0] - '0') * 10 + (s[1] - '0'));
  return true;
}

static AvrUpdate make(AvrUpdate::Kind kind, Zone zone, bool on, uint8_t level = 0) {
  AvrUpdate u;
  u.kind = kind;
  u.zone = zone;
  u.on = on;
  u.level = level;
  return u;
}

AvrUpdate avrParseLine(const char* line) {
  struct Fixed {
    const char* text;
    AvrUpdate::Kind kind;
    Zone zone;
    bool on;
  };
  static const Fixed FIXED[] = {
      {"ZMON", AvrUpdate::Power, Zone::Main, true},   {"ZMOFF", AvrUpdate::Power, Zone::Main, false},
      {"Z2ON", AvrUpdate::Power, Zone::Zone2, true},  {"Z2OFF", AvrUpdate::Power, Zone::Zone2, false},
      {"MUON", AvrUpdate::Mute, Zone::Main, true},    {"MUOFF", AvrUpdate::Mute, Zone::Main, false},
      {"Z2MUON", AvrUpdate::Mute, Zone::Zone2, true}, {"Z2MUOFF", AvrUpdate::Mute, Zone::Zone2, false},
  };
  for (const Fixed& f : FIXED) {
    if (strcmp(line, f.text) == 0) return make(f.kind, f.zone, f.on);
  }

  if (strcmp(line, "PWSTANDBY") == 0) {
    AvrUpdate u;
    u.kind = AvrUpdate::Standby;
    return u;
  }

  uint8_t level = 0;
  if (strncmp(line, "MVMAX ", 6) == 0) {
    if (parseLevel(line + 6, level)) return make(AvrUpdate::MaxVolume, Zone::Main, false, level);
    return AvrUpdate();
  }
  if (strncmp(line, "MV", 2) == 0 && parseLevel(line + 2, level)) {
    return make(AvrUpdate::Volume, Zone::Main, false, level);
  }
  if (strncmp(line, "Z2", 2) == 0 && parseLevel(line + 2, level)) {
    return make(AvrUpdate::Volume, Zone::Zone2, false, level);
  }
  return AvrUpdate();
}

static size_t emit(char* out, size_t n, const char* fmt, const char* a, unsigned b = 0) {
  int len = snprintf(out, n, fmt, a, b);
  if (len < 0 || static_cast<size_t>(len) >= n) {
    if (n > 0) out[0] = '\0';
    return 0;
  }
  return static_cast<size_t>(len);
}

size_t avrPowerCmd(Zone z, bool on, char* out, size_t n) {
  const char* prefix = (z == Zone::Main) ? "ZM" : "Z2";
  return emit(out, n, on ? "%sON" : "%sOFF", prefix);
}

size_t avrVolumeCmd(Zone z, uint8_t level, char* out, size_t n) {
  if (level > AVR_MAX_LEVEL) {
    if (n > 0) out[0] = '\0';
    return 0;
  }
  return emit(out, n, "%s%02u", (z == Zone::Main) ? "MV" : "Z2", level);
}

size_t avrHeosSourceCmd(Zone z, char* out, size_t n) { return emit(out, n, "%sNET", (z == Zone::Main) ? "SI" : "Z2"); }
