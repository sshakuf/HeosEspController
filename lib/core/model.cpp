#include "model.h"

bool modelApply(Model& m, const AvrUpdate& u) {
  ZoneState& z = m.zone[static_cast<int>(u.zone)];
  switch (u.kind) {
    case AvrUpdate::Power: {
      bool changed = !z.known || z.on != u.on;
      z.known = true;
      z.on = u.on;
      return changed;
    }
    case AvrUpdate::Volume: {
      bool changed = z.volume != u.level;
      z.volume = u.level;
      return changed;
    }
    case AvrUpdate::Mute: {
      bool changed = z.muted != u.on;
      z.muted = u.on;
      return changed;
    }
    case AvrUpdate::MaxVolume: {
      bool changed = m.receiverMax != u.level;
      m.receiverMax = u.level;
      return changed;
    }
    case AvrUpdate::Standby: {
      bool changed = false;
      for (ZoneState& s : m.zone) {
        changed = changed || !s.known || s.on;
        s.known = true;
        s.on = false;
      }
      return changed;
    }
    case AvrUpdate::None:
      break;
  }
  return false;
}

uint8_t volumeLimit(const Model& m, uint8_t cap) { return cap < m.receiverMax ? cap : m.receiverMax; }

bool volumeRequest(const Model& m, Zone z, int requested, uint8_t cap, uint8_t& out) {
  const ZoneState& s = m.zone[static_cast<int>(z)];
  if (!s.known || !s.on) return false;
  int limit = volumeLimit(m, cap);
  if (requested < 0) requested = 0;
  if (requested > limit) requested = limit;
  out = static_cast<uint8_t>(requested);
  return true;
}

bool RateLimiter::offer(uint8_t v, uint32_t nowMs, uint8_t& send) {
  if (haveLast_ && v == last_) {
    havePending_ = false;
    return false;
  }
  if (!everSent_ || static_cast<uint32_t>(nowMs - lastSendMs_) >= intervalMs_) {
    everSent_ = true;
    lastSendMs_ = nowMs;
    haveLast_ = true;
    last_ = v;
    havePending_ = false;
    send = v;
    return true;
  }
  havePending_ = true;
  pending_ = v;
  return false;
}

bool avrSendAllowed(const Model& m, const char* cmd, uint8_t cap) {
  AvrUpdate u = avrParseLine(cmd);  // a volume command has the same form as a volume status line
  if (u.kind != AvrUpdate::Volume) return true;
  const ZoneState& s = m.zone[static_cast<int>(u.zone)];
  return s.known && s.on && u.level <= volumeLimit(m, cap);
}

bool RateLimiter::poll(uint32_t nowMs, uint8_t& send) {
  if (!havePending_ || static_cast<uint32_t>(nowMs - lastSendMs_) < intervalMs_) return false;
  lastSendMs_ = nowMs;
  haveLast_ = true;
  last_ = pending_;
  havePending_ = false;
  send = pending_;
  return true;
}

bool RateLimiter::flush(uint8_t& send) {
  bool had = havePending_;
  if (had) send = pending_;
  endDrag();
  return had;
}

void RateLimiter::cancel() { endDrag(); }

// The next drag starts clean: the receiver's volume may have been changed
// elsewhere since, so a value equal to the last one sent must go out again.
void RateLimiter::endDrag() {
  havePending_ = false;
  haveLast_ = false;
}
