#pragma once

// Wi-Fi, using the network baked in from .env. There is no other way to configure it.
// powerSave: let the Wi-Fi radio nap between beacons (for battery; costs a
// little latency). Without it the radio is always on.
void netBegin(bool powerSave);
bool netUp();

// Call regularly. If the network has not come up, starts the join again every
// 10 seconds, and restarts the Wi-Fi radio itself on every third try.
void netLoop();
