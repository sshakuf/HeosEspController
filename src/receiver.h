#pragma once

#include <stdint.h>

#include "model.h"

// Owns the two connections to the receiver (control port 23 and HEOS 1255)
// in its own task, and the model of what the receiver has reported.

// NotAnswering: the receiver takes the control connection but says nothing
// (its control service is hung). Zones cannot be read or set; playback may still work.
enum class Link : uint8_t { NoWifi, Searching, Connecting, Ready, NotAnswering };

struct Command {
  enum Kind : uint8_t { SetPower, SetVolume, DragEnd, TogglePlay, NextTrack } kind;
  Zone zone;      // SetPower, SetVolume, DragEnd
  bool on;        // SetPower
  uint8_t level;  // SetVolume: the requested level; it is clamped and rate-limited here
};

void receiverBegin();

// Closes both connections cleanly and stops the task. Call before sleeping or
// restarting, so the receiver is not left holding dead connections.
void receiverShutdown();

// Safe from any task. false if the queue is full (the command is dropped).
bool receiverSend(const Command& c);

// A copy of the current state.
Model receiverSnapshot();

// Ready means the control port is connected, so zone controls work.
// Playback needs Model::heosLink as well.
Link receiverLink();

// Goes up on every change to the model or link, and whenever a command went
// unconfirmed (so the UI redraws from the model and a control snaps back).
uint32_t receiverGeneration();
