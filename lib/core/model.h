#pragma once

#include <stdint.h>

#include "avr_protocol.h"
#include "heos_protocol.h"

// What the receiver has told us. Nothing here is ever set optimistically.
struct ZoneState {
  bool known = false;
  bool on = false;
  uint8_t volume = 0;
  bool muted = false;
};

struct Model {
  ZoneState zone[2];
  uint8_t receiverMax = AVR_MAX_LEVEL;
  PlayState play = PlayState::Unknown;
  char title[128] = "";  // what is playing, "" if unknown or nothing
  bool avrLink = false;
  bool heosLink = false;
};

// Applies one status update. true if anything changed.
bool modelApply(Model& m, const AvrUpdate& u);

// Highest level that may ever be sent: the lower of the configured cap and the receiver's own maximum.
uint8_t volumeLimit(const Model& m, uint8_t cap);

// The level to send for a requested level, clamped to [0, limit].
// false = send nothing: the zone is off, or its state is not known yet.
bool volumeRequest(const Model& m, Zone z, int requested, uint8_t cap, uint8_t& out);

// The last check before a control-port command is written to the socket: a
// volume command is let through only if its zone is known to be on and the
// level is within the limit. Everything else (power, queries) always passes.
bool avrSendAllowed(const Model& m, const char* cmd, uint8_t cap);

// Thins out a stream of values (a finger dragging) to one per interval,
// always remembering the latest so the final value is never lost.
class RateLimiter {
 public:
  explicit RateLimiter(uint32_t intervalMs) : intervalMs_(intervalMs) {}
  bool offer(uint8_t v, uint32_t nowMs, uint8_t& send);  // true: send `send` now
  bool poll(uint32_t nowMs, uint8_t& send);  // true: a waiting value is now due, send it
  bool flush(uint8_t& send);  // end of drag: true if a newer value is still unsent
  void cancel();              // end of drag, dropping anything pending

 private:
  void endDrag();
  uint32_t intervalMs_;
  uint32_t lastSendMs_ = 0;
  bool everSent_ = false;   // for spacing
  bool haveLast_ = false;   // for not repeating a value within one drag
  uint8_t last_ = 0;
  bool havePending_ = false;
  uint8_t pending_ = 0;
};
