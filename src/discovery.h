#pragma once

#include <IPAddress.h>

// Finds the receiver on the LAN by SSDP. Blocks for up to timeoutMs.
// true and `out` set to the first HEOS device that answers.
bool discoverReceiver(IPAddress& out, uint32_t timeoutMs = 3000);
