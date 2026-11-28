#pragma once

// Firmware updates over Wi-Fi (`pio run -e ota -t upload`). Only active when
// OTA_PASSWORD is set in .env; the remote shows up as receiver-remote.local.

// onProgress(percent) is called while an update is being received, so the
// screen can show it; percent is 0-100, or -1 if the update failed.
void otaBegin(void (*onProgress)(int percent));
void otaLoop();     // call from loop()
bool otaActive();   // an update is in progress: do not sleep
