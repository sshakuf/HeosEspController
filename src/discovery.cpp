#include "discovery.h"

#include <Arduino.h>
#include <WiFiUdp.h>

static const char SEARCH_TARGET[] = "urn:schemas-denon-com:device:ACT-Denon:1";
static const uint16_t SSDP_PORT = 1900;
static const uint16_t LOCAL_PORT = 51900;

bool discoverReceiver(IPAddress& out, uint32_t timeoutMs) {
  static const char REQUEST[] =
      "M-SEARCH * HTTP/1.1\r\n"
      "HOST: 239.255.255.250:1900\r\n"
      "MAN: \"ssdp:discover\"\r\n"
      "MX: 2\r\n"
      "ST: urn:schemas-denon-com:device:ACT-Denon:1\r\n\r\n";

  WiFiUDP udp;
  if (!udp.begin(LOCAL_PORT)) return false;

  IPAddress group(239, 255, 255, 250);
  for (int i = 0; i < 2; ++i) {  // UDP is lossy: ask twice
    udp.beginPacket(group, SSDP_PORT);
    udp.write(reinterpret_cast<const uint8_t*>(REQUEST), sizeof(REQUEST) - 1);
    udp.endPacket();
    delay(50);
  }

  bool found = false;
  uint32_t start = millis();
  char buf[768];
  while (!found && millis() - start < timeoutMs) {
    int size = udp.parsePacket();
    if (size <= 0) {
      delay(20);
      continue;
    }
    int n = udp.read(buf, sizeof(buf) - 1);
    if (n <= 0) continue;
    buf[n] = '\0';
    if (strstr(buf, SEARCH_TARGET)) {
      out = udp.remoteIP();
      found = true;
    }
  }
  udp.stop();
  return found;
}
