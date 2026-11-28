# Receiver Remote (ESP32-S3 round AMOLED) Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Firmware for the Waveshare ESP32-S3-Touch-AMOLED-1.75 that turns the two zones of a Marantz SR5015 on/off, sets each zone's volume, and toggles play/pause, from a split-screen touch UI.

**Architecture:** Pure, host-tested C++ in `lib/core/` (protocol parsing, state model, volume rules, touch geometry) with no Arduino types. Thin device code in `src/` owns Wi-Fi, two TCP connections (receiver control on 23, HEOS on 1255) and the LVGL screen. A network task and the LVGL task talk through FreeRTOS queues.

**Tech Stack:** PlatformIO, pioarduino platform (arduino-esp32 3.x), LVGL 8.4.0, GFX Library for Arduino (CO5300), SensorLib 0.3.1 (CST9217), XPowersLib 0.2.6 (AXP2101), ArduinoJson 7, Unity tests on the `native` env.

**Spec:** `docs/superpowers/specs/2026-11-27-heos-remote-design.md`. Working Mac references for both protocols: `tools/heos_probe.py`, `tools/remote.py`. Recorded receiver output: `tools/fixtures.jsonl`.

## Global Constraints

- The folder is not a git repository. Do not `git init` or commit unless the owner asks; there are no commit steps.
- Pins, verbatim from the spec: display CO5300 QSPI CS 12, SCLK 38, D0-D3 4/5/6/7, RST 39, TE 13; touch CST9217 I2C 0x5A, SDA 15, SCL 14, INT 11, RST 40; AXP2101 0x34; TCA9554 0x20; BOOT GPIO0. 466x466, 16 MB flash, 8 MB PSRAM.
- Wi-Fi and settings come only from a git-ignored `.env` (`WIFI_SSID`, `WIFI_PASSWORD`, optional `VOLUME_CAP` default 60, `ZONE1_NAME` default `Main`, `ZONE2_NAME` default `Zone 2`). No hotspot, portal or NVS credentials. Build fails with a clear message if `.env` or a required key is missing.
- No receiver IP in firmware: discover by SSDP, ST `urn:schemas-denon-com:device:ACT-Denon:1`.
- A zone that is off is never sent a volume command. No volume above `min(VOLUME_CAP, receiver MVMAX)` is ever sent.
- The UI shows only state confirmed by the receiver; a control snaps back if no confirmation arrives within 3 s.
- Only `src/ui*` includes LVGL; only `src/board*` knows pins; nothing in `lib/core/` includes Arduino headers.
- Colours: background `#000000`, Main `#ffb020`, Zone 2 `#2fd3c8`, numerals `#ffffff`, off text `#555555`, Spotify `#1DB954`.
- If Task 2 cannot get display and touch working on Arduino, stop and report; the spec's fallback is ESP-IDF and needs a new plan.

## Review Focus

1. Status lines that look like volume or power but are not (`Z2NET`, `Z2SLPOFF`, `MVMAX 98`, `SVOFF`): must be ignored or parsed as what they are. Test in Task 3.
2. Half-step volumes (`MV425`, `Z2365`): level reads as 42 / 36, not 425. Test in Task 3.
3. TCP data arriving split mid-line or several lines in one read, on both ports: every line parsed exactly once. Test in Task 3 (`LineBuffer`).
4. A zone turning off from elsewhere while its arc is being dragged: sending stops at once and the pending value is dropped. Test in Task 5.
5. `.env` values containing spaces, `#`, quotes, `$` or backslashes (Wi-Fi passwords): arrive in firmware byte-for-byte. Test in Task 1.

---

### Task 1: Project scaffold and `.env` build settings

**Files:**
- Create: `platformio.ini`, `.gitignore`, `.env.example`, `scripts/load_env.py`, `scripts/test_load_env.py`, `src/main.cpp`

**Interfaces:**
- Produces: C macros `WIFI_SSID`, `WIFI_PASSWORD`, `ZONE1_NAME`, `ZONE2_NAME` (string literals) and `VOLUME_CAP` (integer), generated into `include/env_config.h` (git-ignored) by the pre-build script. PlatformIO envs `esp32s3` and `native`.
- Produces: `scripts/load_env.py` functions `parse_env(text: str) -> dict[str, str]` and `render_header(values: dict[str, str]) -> str`.

- [ ] **Step 1: Write `scripts/test_load_env.py` (unittest)**

```python
def test_plain(self):       self.assertEqual(parse_env("WIFI_SSID=home\n")["WIFI_SSID"], "home")
def test_quotes(self):      self.assertEqual(parse_env('WIFI_PASSWORD="a b#c"\n')["WIFI_PASSWORD"], "a b#c")
def test_unquoted_hash(self): self.assertEqual(parse_env("WIFI_PASSWORD=ab#cd\n")["WIFI_PASSWORD"], "ab#cd")
def test_comment_blank(self): self.assertEqual(parse_env("# x\n\nA=1\n"), {"A": "1"})
def test_escape(self):
    h = render_header({"WIFI_SSID": "s", "WIFI_PASSWORD": 'p"\\$ x'})
    self.assertIn(r'#define WIFI_PASSWORD "p\"\\$ x"', h)
def test_defaults(self):
    h = render_header({"WIFI_SSID": "s", "WIFI_PASSWORD": "p"})
    self.assertIn("#define VOLUME_CAP 60", h); self.assertIn('#define ZONE2_NAME "Zone 2"', h)
def test_missing_required(self):
    with self.assertRaises(SystemExit): render_header({"WIFI_SSID": "s"})
def test_cap_range(self):
    with self.assertRaises(SystemExit): render_header({"WIFI_SSID": "s", "WIFI_PASSWORD": "p", "VOLUME_CAP": "120"})
```

- [ ] **Step 2: Run** `python3 -m unittest scripts/test_load_env.py` — expect import failure.
- [ ] **Step 3: Implement `scripts/load_env.py`.** `#` starts a comment only at line start. `VOLUME_CAP` must be an integer 1-98. When run by PlatformIO (`Import("env")` succeeds) it reads `$PROJECT_DIR/.env` and writes `include/env_config.h`; a missing file exits with `"Create .env from .env.example (WIFI_SSID, WIFI_PASSWORD)"`. Guard the PlatformIO part so the module imports cleanly under unittest.
- [ ] **Step 4: Run** the unittest again — expect 8 passing.
- [ ] **Step 5: Write `platformio.ini`**

```ini
[platformio]
default_envs = esp32s3

[env:esp32s3]
platform = https://github.com/pioarduino/platform-espressif32/releases/download/stable/platform-espressif32.zip
board = esp32-s3-devkitc-1
framework = arduino
board_upload.flash_size = 16MB
board_build.arduino.memory_type = qio_opi
board_build.partitions = default_16MB.csv
monitor_speed = 115200
extra_scripts = pre:scripts/load_env.py
build_flags = -DARDUINO_USB_CDC_ON_BOOT=1 -DBOARD_HAS_PSRAM -DLV_CONF_INCLUDE_SIMPLE -Iinclude
lib_deps =
  lvgl/lvgl@8.4.0
  moononournation/GFX Library for Arduino
  lewisxhe/SensorLib@0.3.1
  lewisxhe/XPowersLib@0.2.6
  bblanchon/ArduinoJson@^7

[env:native]
platform = native
test_framework = unity
build_flags = -std=gnu++17
lib_deps = bblanchon/ArduinoJson@^7
```

Pin the GFX library to whatever version resolves once Task 2 works.
- [ ] **Step 6:** `.gitignore`: `.pio/`, `.env`, `include/env_config.h`, `.superpowers/`, `tools/fixtures.jsonl`. `.env.example` lists the five keys with comments. `src/main.cpp`: includes `env_config.h`, prints `"ssid length %d, cap %d"` on Serial every 2 s.
- [ ] **Step 7: Verify.** `pio run -e esp32s3` with no `.env` fails showing the "Create .env" message; after the owner creates `.env`, it builds.

### Task 2: Board bring-up (gate)

**Files:**
- Create: `src/board.h`, `src/board.cpp`, `include/lv_conf.h`
- Modify: `src/main.cpp`

**Interfaces:**
- Produces: `void boardInit();` (PMIC rails, display, touch, LVGL display + input drivers registered, LVGL tick), `void boardSetBrightness(uint8_t level);` (0-255, CO5300 panel command), `void boardLoop();` (calls `lv_timer_handler`).

- [ ] **Step 1: Implement `boardInit`.** Start from Waveshare's `examples/arduino/06_LVGL_Widgets` in `waveshareteam/ESP32-S3-Touch-AMOLED-1.75` (read it first; it is the reference for init order, the display column offset, and the AXP2101 rails). Use `Arduino_ESP32QSPI` + `Arduino_CO5300` and SensorLib's CST92xx driver. LVGL draw buffer: two buffers of 466x40 pixels allocated from PSRAM. Register an LVGL `rounder_cb` that expands every flush area to even x1/y1 and odd x2/y2 (the CO5300 requires even-aligned windows). `lv_conf.h`: 16-bit colour, `LV_COLOR_16_SWAP` as the example sets it, Montserrat 14, 20 and 48 enabled, `LV_USE_ARC 1`.
- [ ] **Step 2: Test screen in `main.cpp`.** Black background; a centred label "touch me"; an LVGL arc filling the screen edge; on touch, the label shows `x,y`.
- [ ] **Step 3: Verify on the board (owner present).** `pio run -e esp32s3 -t upload && pio device monitor`. Pass = text is sharp and centred, the arc is a clean circle with no torn or shifted columns, the four screen edges report touch coordinates near 0 and 465 in the right orientation, and `boardSetBrightness(40)` visibly dims. **If this cannot be made to pass, stop here and report.**

### Task 3: Receiver protocol and line buffering (host-tested)

**Files:**
- Create: `lib/core/line_buffer.h`, `lib/core/avr_protocol.h`, `lib/core/avr_protocol.cpp`
- Test: `test/test_avr/test_avr.cpp`

**Interfaces:**
- Produces:

```cpp
enum class Zone : uint8_t { Main = 0, Zone2 = 1 };

struct AvrUpdate {
  enum Kind : uint8_t { None, Power, Volume, Mute, MaxVolume } kind = None;
  Zone zone = Zone::Main;
  bool on = false;      // Power, Mute
  uint8_t level = 0;    // Volume, MaxVolume: whole steps, half step dropped
};
AvrUpdate avrParseLine(const char* line);
// Each writes a NUL-terminated command WITHOUT the trailing '\r'; returns length, 0 if it does not fit.
size_t avrPowerCmd(Zone z, bool on, char* out, size_t n);       // "ZMON" "ZMOFF" "Z2ON" "Z2OFF"
size_t avrVolumeCmd(Zone z, uint8_t level, char* out, size_t n); // "MV35" "Z207"
extern const char* const AVR_QUERIES[];   // "ZM?","MV?","Z2?"
extern const size_t AVR_QUERY_COUNT;

// Splits a byte stream on a delimiter. Lines longer than N-1 are discarded whole.
template <size_t N> class LineBuffer {
 public:
  explicit LineBuffer(const char* delim);          // "\r" for the receiver, "\r\n" for HEOS
  template <typename F> void feed(const char* data, size_t len, F onLine); // onLine(const char*)
};
```

- [ ] **Step 1: Write the failing tests**

```cpp
void test_power()   { auto u = avrParseLine("ZMON");  TEST_ASSERT_EQUAL(AvrUpdate::Power, u.kind); TEST_ASSERT_TRUE(u.on); TEST_ASSERT_EQUAL((int)Zone::Main, (int)u.zone);
                      u = avrParseLine("Z2OFF");      TEST_ASSERT_EQUAL(AvrUpdate::Power, u.kind); TEST_ASSERT_FALSE(u.on); TEST_ASSERT_EQUAL((int)Zone::Zone2, (int)u.zone); }
void test_volume()  { TEST_ASSERT_EQUAL(42, avrParseLine("MV42").level); TEST_ASSERT_EQUAL(AvrUpdate::Volume, avrParseLine("Z236").kind); TEST_ASSERT_EQUAL(36, avrParseLine("Z236").level); }
void test_half()    { TEST_ASSERT_EQUAL(42, avrParseLine("MV425").level); TEST_ASSERT_EQUAL(36, avrParseLine("Z2365").level); }
void test_max()     { auto u = avrParseLine("MVMAX 98"); TEST_ASSERT_EQUAL(AvrUpdate::MaxVolume, u.kind); TEST_ASSERT_EQUAL(98, u.level); }
void test_mute()    { TEST_ASSERT_TRUE(avrParseLine("MUON").on); auto u = avrParseLine("Z2MUOFF"); TEST_ASSERT_EQUAL(AvrUpdate::Mute, u.kind); TEST_ASSERT_EQUAL((int)Zone::Zone2, (int)u.zone); }
void test_ignored() { for (auto s : {"Z2NET","Z2SLPOFF","SVOFF","SINET","PWON","","Z2","MV","MVX1","Z2ONX"}) TEST_ASSERT_EQUAL(AvrUpdate::None, avrParseLine(s).kind); }
void test_cmds()    { char b[8]; avrPowerCmd(Zone::Zone2,false,b,8); TEST_ASSERT_EQUAL_STRING("Z2OFF",b); avrVolumeCmd(Zone::Main,35,b,8); TEST_ASSERT_EQUAL_STRING("MV35",b);
                      avrVolumeCmd(Zone::Zone2,7,b,8); TEST_ASSERT_EQUAL_STRING("Z207",b); TEST_ASSERT_EQUAL(0, avrVolumeCmd(Zone::Main,35,b,3)); }
void test_lines_split()   { /* feed "ZMO" then "N\rMV4" then "2\r" -> exactly "ZMON","MV42" */ }
void test_lines_batched() { /* feed "Z2ON\rZ2NET\rZ242\r" in one call -> three lines in order */ }
void test_lines_crlf()    { /* delim "\r\n": feed "{a}\r" then "\n{b}\r\n" -> "{a}","{b}" */ }
void test_lines_overlong(){ /* LineBuffer<8>: feed 20 bytes then "\rOK\r" -> only "OK" */ }
```

- [ ] **Step 2: Run** `pio test -e native -f test_avr` — expect compile failure.
- [ ] **Step 3: Implement** the three files to the interface above.
- [ ] **Step 4: Run** `pio test -e native -f test_avr` — expect all pass.

### Task 4: HEOS protocol (host-tested)

**Files:**
- Create: `lib/core/heos_protocol.h`, `lib/core/heos_protocol.cpp`
- Test: `test/test_heos/test_heos.cpp`

**Interfaces:**
- Produces:

```cpp
enum class PlayState : uint8_t { Unknown, Playing, Paused, Stopped };

struct HeosMsg {
  enum Kind : uint8_t { Other, Players, PlayStateReply, PlayStateEvent, Failed } kind = Other;
  int32_t pid = 0;                         // Players: first player; others: the pid in the message
  PlayState state = PlayState::Unknown;    // PlayStateReply, PlayStateEvent
};
bool heosParse(const char* jsonLine, HeosMsg& out);   // false if not valid JSON
// Each writes "heos://...": no trailing "\r\n"; returns length, 0 if it does not fit.
size_t heosCmdGetPlayers(char* out, size_t n);
size_t heosCmdRegisterEvents(char* out, size_t n);
size_t heosCmdGetPlayState(int32_t pid, char* out, size_t n);
size_t heosCmdSetPlayState(int32_t pid, bool play, char* out, size_t n);
```

- [ ] **Step 1: Write the failing tests**, using these exact lines (the first is real output from the owner's receiver):

```cpp
const char* PLAYERS = R"({"heos":{"command":"player/get_players","result":"success","message":""},"payload":[{"name":"Marantz SR5015","pid":-1966420925,"model":"Marantz SR5015","version":"3.139.175","ip":"192.168.0.58","network":"wired","lineout":0,"serial":"X"}]})";
const char* STATE   = R"({"heos":{"command":"player/get_play_state","result":"success","message":"pid=-1966420925&state=pause"}})";
const char* EVENT   = R"({"heos":{"command":"event/player_state_changed","message":"pid=-1966420925&state=play"}})";
const char* FAIL    = R"({"heos":{"command":"player/set_play_state","result":"fail","message":"eid=2&text=ID Not Valid&pid=1"}})";
const char* BUSY    = R"({"heos":{"command":"player/get_players","result":"success","message":"command under process"}})";

void test_players() { HeosMsg m; TEST_ASSERT_TRUE(heosParse(PLAYERS, m)); TEST_ASSERT_EQUAL(HeosMsg::Players, m.kind); TEST_ASSERT_EQUAL_INT32(-1966420925, m.pid); }
void test_state()   { HeosMsg m; heosParse(STATE, m); TEST_ASSERT_EQUAL(HeosMsg::PlayStateReply, m.kind); TEST_ASSERT_EQUAL((int)PlayState::Paused, (int)m.state); TEST_ASSERT_EQUAL_INT32(-1966420925, m.pid); }
void test_event()   { HeosMsg m; heosParse(EVENT, m); TEST_ASSERT_EQUAL(HeosMsg::PlayStateEvent, m.kind); TEST_ASSERT_EQUAL((int)PlayState::Playing, (int)m.state); }
void test_fail()    { HeosMsg m; heosParse(FAIL, m);  TEST_ASSERT_EQUAL(HeosMsg::Failed, m.kind); }
void test_busy()    { HeosMsg m; heosParse(BUSY, m);  TEST_ASSERT_EQUAL(HeosMsg::Other, m.kind); }
void test_garbage() { HeosMsg m; TEST_ASSERT_FALSE(heosParse("not json", m)); }
void test_cmds()    { char b[96]; heosCmdSetPlayState(-1966420925, true, b, 96);
                      TEST_ASSERT_EQUAL_STRING("heos://player/set_play_state?pid=-1966420925&state=play", b);
                      heosCmdRegisterEvents(b, 96); TEST_ASSERT_EQUAL_STRING("heos://system/register_for_change_events?enable=on", b); }
```

- [ ] **Step 2: Run** `pio test -e native -f test_heos` — expect compile failure.
- [ ] **Step 3: Implement** with ArduinoJson (`JsonDocument` with a filter for `heos` and `payload[0].pid`). `message` is a `key=value&...` string.
- [ ] **Step 4: Run** `pio test -e native -f test_heos` — expect all pass.

### Task 5: State model, volume rules, touch geometry (host-tested)

**Files:**
- Create: `lib/core/model.h`, `lib/core/model.cpp`, `lib/core/geometry.h`, `lib/core/geometry.cpp`
- Test: `test/test_model/test_model.cpp`, `test/test_geometry/test_geometry.cpp`

**Interfaces:**
- Consumes: `Zone`, `AvrUpdate` (Task 3), `PlayState` (Task 4).
- Produces:

```cpp
struct ZoneState { bool known = false; bool on = false; uint8_t volume = 0; bool muted = false; };
struct Model {
  ZoneState zone[2];
  uint8_t receiverMax = 98;
  PlayState play = PlayState::Unknown;
  bool avrLink = false, heosLink = false;
};
bool modelApply(Model& m, const AvrUpdate& u);                 // true if anything changed
uint8_t volumeLimit(const Model& m, uint8_t cap);              // min(cap, receiverMax)
// The level to send for a requested level, clamped to [0, limit]. false = send nothing (zone off or unknown).
bool volumeRequest(const Model& m, Zone z, int requested, uint8_t cap, uint8_t& out);

// At most one value per interval; always remembers the latest.
class RateLimiter {
 public:
  explicit RateLimiter(uint32_t intervalMs);
  bool offer(uint8_t v, uint32_t nowMs, uint8_t& send); // true: send `send` now
  bool flush(uint8_t& send);                            // on release: true if a newer value is still unsent
  void cancel();                                        // drop anything pending
};

// Screen is 466x466, centre (233,233), y grows downward.
enum class Hit : uint8_t { None, MainArc, Zone2Arc, MainHalf, Zone2Half, PlayPause, Spotify };
Hit hitTest(int x, int y);
// Level 0..limit for a touch on that zone's arc; clamps beyond the arc ends.
uint8_t arcLevel(Zone z, int x, int y, uint8_t limit);
```

Geometry constants (builder's decision, put in `geometry.h`): arc strip is radius >= 180 from centre. Angles are measured from the downward vertical, 0 at the bottom, increasing up each side. Each arc spans 25 to 155 degrees on its own side (Main left, Zone 2 right); level = limit x (angle - 25) / 130. Play/pause: circle centre (233,233) radius 44. Spotify: circle centre (233,372) radius 38. Inside radius 180 and outside both buttons: x < 233 is `MainHalf`, otherwise `Zone2Half`. Strip touches outside 25-155 degrees are `None`. Buttons win over halves.

- [ ] **Step 1: Write the failing tests**

```cpp
// test_model.cpp
void test_apply()        { Model m; AvrUpdate u; u.kind=AvrUpdate::Power; u.zone=Zone::Zone2; u.on=true;
                           TEST_ASSERT_TRUE(modelApply(m,u)); TEST_ASSERT_TRUE(m.zone[1].on && m.zone[1].known); TEST_ASSERT_FALSE(modelApply(m,u)); }
void test_apply_max()    { Model m; AvrUpdate u; u.kind=AvrUpdate::MaxVolume; u.level=80; modelApply(m,u); TEST_ASSERT_EQUAL(80, m.receiverMax); }
void test_limit()        { Model m; TEST_ASSERT_EQUAL(60, volumeLimit(m,60)); m.receiverMax=50; TEST_ASSERT_EQUAL(50, volumeLimit(m,60)); }
void test_off_zone()     { Model m; m.zone[0].known=true; m.zone[0].on=false; uint8_t o; TEST_ASSERT_FALSE(volumeRequest(m,Zone::Main,30,60,o)); }
void test_unknown_zone() { Model m; uint8_t o; TEST_ASSERT_FALSE(volumeRequest(m,Zone::Zone2,30,60,o)); }
void test_clamp()        { Model m; m.zone[1].known=m.zone[1].on=true; uint8_t o;
                           TEST_ASSERT_TRUE(volumeRequest(m,Zone::Zone2,95,60,o)); TEST_ASSERT_EQUAL(60,o);
                           volumeRequest(m,Zone::Zone2,-4,60,o); TEST_ASSERT_EQUAL(0,o); }
void test_rate()         { RateLimiter r(200); uint8_t s;
                           TEST_ASSERT_TRUE(r.offer(30,1000,s)); TEST_ASSERT_EQUAL(30,s);
                           TEST_ASSERT_FALSE(r.offer(31,1050,s)); TEST_ASSERT_FALSE(r.offer(32,1100,s));
                           TEST_ASSERT_TRUE(r.offer(33,1200,s)); TEST_ASSERT_EQUAL(33,s);
                           TEST_ASSERT_FALSE(r.flush(s)); }
void test_flush_latest() { RateLimiter r(200); uint8_t s; r.offer(30,0,s); r.offer(35,50,s); TEST_ASSERT_TRUE(r.flush(s)); TEST_ASSERT_EQUAL(35,s); TEST_ASSERT_FALSE(r.flush(s)); }
void test_cancel()       { RateLimiter r(200); uint8_t s; r.offer(30,0,s); r.offer(35,50,s); r.cancel(); TEST_ASSERT_FALSE(r.flush(s)); }  // zone went off mid-drag

// test_geometry.cpp
void test_buttons() { TEST_ASSERT_EQUAL((int)Hit::PlayPause,(int)hitTest(233,233)); TEST_ASSERT_EQUAL((int)Hit::Spotify,(int)hitTest(233,372)); }
void test_halves()  { TEST_ASSERT_EQUAL((int)Hit::MainHalf,(int)hitTest(120,233)); TEST_ASSERT_EQUAL((int)Hit::Zone2Half,(int)hitTest(346,233)); }
void test_arcs()    { TEST_ASSERT_EQUAL((int)Hit::MainArc,(int)hitTest(20,233)); TEST_ASSERT_EQUAL((int)Hit::Zone2Arc,(int)hitTest(446,233)); }
void test_gaps()    { TEST_ASSERT_EQUAL((int)Hit::None,(int)hitTest(233,455)); TEST_ASSERT_EQUAL((int)Hit::None,(int)hitTest(233,10)); TEST_ASSERT_EQUAL((int)Hit::None,(int)hitTest(-5,900)); }
void test_level()   { TEST_ASSERT_EQUAL(30, arcLevel(Zone::Main,20,233,60));      // 90 degrees = halfway
                      TEST_ASSERT_EQUAL(30, arcLevel(Zone::Zone2,446,233,60));
                      TEST_ASSERT_EQUAL(0,  arcLevel(Zone::Main,200,460,60));     // below the arc start clamps to 0
                      TEST_ASSERT_EQUAL(60, arcLevel(Zone::Zone2,260,5,60)); }    // above the arc end clamps to limit
```

- [ ] **Step 2: Run** `pio test -e native -f test_model -f test_geometry` — expect compile failure.
- [ ] **Step 3: Implement** the four files.
- [ ] **Step 4: Run** `pio test -e native` — expect every suite passing.

### Task 6: Wi-Fi, discovery and the two connections (on device, serial console)

**Files:**
- Create: `src/net.h`, `src/net.cpp`, `src/discovery.h`, `src/discovery.cpp`, `src/receiver.h`, `src/receiver.cpp`
- Modify: `src/main.cpp`

**Interfaces:**
- Consumes: everything in `lib/core/`; `WIFI_SSID`, `WIFI_PASSWORD`, `VOLUME_CAP`.
- Produces:

```cpp
// net.h
void netBegin();            // starts Wi-Fi with auto-reconnect
bool netUp();

// discovery.h
bool discoverReceiver(IPAddress& out, uint32_t timeoutMs = 3000);   // SSDP M-SEARCH, first responder

// receiver.h  (runs its own FreeRTOS task, pinned to core 0)
enum class Link : uint8_t { NoWifi, Searching, Connecting, Ready };
struct Command { enum Kind : uint8_t { SetPower, SetVolume, DragEnd, TogglePlay } kind; Zone zone; bool on; uint8_t level; };
void receiverBegin();
bool receiverSend(const Command& c);     // from any task; queued; false if the queue is full
Model receiverSnapshot();                // copy of the current model, mutex-protected
Link receiverLink();
uint32_t receiverGeneration();           // increments on every model or link change
```

Task behaviour: wait for Wi-Fi; discover (retry every 10 s); open port 23, send `AVR_QUERIES` 150 ms apart; open port 1255, register for events, get players, get play state. Apply every parsed line to the model. `SetVolume` goes through `volumeRequest` and one `RateLimiter(200)` per zone; `DragEnd` flushes; a zone reported off cancels its limiter. `SetPower` is followed 1.5 s later by `AVR_QUERIES`. `TogglePlay` sends play unless the model says Playing. Any command with no matching status line in 3 s re-sends `AVR_QUERIES` (which makes the UI snap back). On a closed or failed socket: mark that link down, reconnect after 2 s, rediscover after 3 failures. Send `system/heart_beat` on HEOS every 30 s.

- [ ] **Step 1: Implement** the six files.
- [ ] **Step 2: Serial console in `main.cpp` (temporary).** Keys as in `tools/remote.py`: `1`/`2` toggle zones, `u`/`j` and `i`/`k` nudge volume, `p` play/pause, `s` print snapshot. Print the model whenever `receiverGeneration()` changes.
- [ ] **Step 3: Verify on the board against the receiver (owner present).** `pio run -t upload && pio device monitor`. Pass = the printed state matches `python3 tools/remote.py --once` run on the Mac at the same time (this also answers whether the receiver accepts two port-23 connections; if the Mac tool is refused, note it in the spec); every key changes the receiver; `i` on an off zone sends nothing; holding `u` never exceeds the cap; a volume change at the front panel prints within a second; switching the receiver to standby and back recovers without a reset.

### Task 7: Touch UI

**Files:**
- Create: `src/ui.h`, `src/ui.cpp`, `src/ui_spotify.cpp`
- Modify: `src/main.cpp` (remove the serial console)

**Interfaces:**
- Consumes: `boardInit`, `boardLoop`, `boardSetBrightness` (Task 2); `receiverSend`, `receiverSnapshot`, `receiverLink`, `receiverGeneration` (Task 6); `hitTest`, `arcLevel`, `volumeLimit` (Task 5); `ZONE1_NAME`, `ZONE2_NAME`, `VOLUME_CAP`.
- Produces: `void uiBegin();` `void uiLoop();` (call from `loop()` after `boardLoop()`).

Screen, per the spec's layout B and the mockups in `.superpowers/brainstorm/*/content/spotify-button.html` (card A) and `style-b.html` (card 2):

- Two `lv_arc` background/indicator pairs on the screen edge, 22 px wide, spanning the 25-155 degree ranges from Task 5 (Main left in `#ffb020`, Zone 2 right in `#2fd3c8`; background arcs at 15% of that colour). Arcs are display-only (`LV_OBJ_FLAG_CLICKABLE` cleared).
- Each half: zone name in Montserrat 14 in the zone colour, the volume in Montserrat 48 white. Off zone: name `#555555`, "OFF" in Montserrat 20 `#555555` instead of the number, indicator arc hidden.
- Centre play/pause button (shows the pause glyph when Playing, play otherwise; grey when the HEOS link is down). Spotify button at (233,372): green disc with `LV_SYMBOL_AUDIO` in black.
- One full-screen transparent object takes all touch and routes it with `hitTest`: press on an arc starts a drag for that zone (ignored if the zone is off); while dragging, every move sends `SetVolume` with `arcLevel(...)` and the number shows the dragged value; release sends `DragEnd` and the number returns to the model's value. A press that starts on an arc never toggles. A tap (press and release on the same `MainHalf`/`Zone2Half`, under 500 ms, no arc drag) sends `SetPower` with the opposite of the model's state. `PlayPause` tap sends `TogglePlay`. `Spotify` tap opens the Spotify page.
- Spotify page (`ui_spotify.cpp`): black screen, green disc, text "Spotify" and "Coming soon"; a tap anywhere returns to the main screen.
- Status overlay replaces the main screen when `receiverLink()` is not `Ready`: "Connecting to <WIFI_SSID>…", "Looking for receiver…", or "Connecting…".
- Redraw from `receiverSnapshot()` only when `receiverGeneration()` changes.
- Idle: `boardSetBrightness(40)` after 30 s without touch, `0` after 2 min, full on touch; the touch that wakes the screen from 0 does nothing else.

- [ ] **Step 1: Implement** `ui.cpp` and `ui_spotify.cpp`.
- [ ] **Step 2: Verify on the board (owner present).** Checklist: both halves show the same numbers as `tools/remote.py`; tapping each half toggles that zone and the half changes only after the receiver confirms; dragging each arc changes only that zone, smoothly, and stops at the cap; an off zone's arc does nothing; starting a drag never toggles power; play/pause works and its glyph follows a change made in the HEOS app; the Spotify button opens the page and a tap returns; the screen dims, sleeps and wakes without acting.

### Task 8: Failure behaviour and wrap-up

**Files:**
- Modify: whichever of `src/receiver.cpp`, `src/ui.cpp` the checks expose
- Create: `README.md`

- [ ] **Step 1: Verify on the board (owner present), fixing what fails.** Wrong Wi-Fi password in `.env`: screen stays on "Connecting to …", no crash. Receiver's network cable pulled for 30 s: overlay appears, controls recover by themselves after reconnect. Receiver powered off at the wall and back: same. Volume turned at the front panel while dragging the same zone's arc: the arc ends at the value last sent on release. Leave it running for an hour with the screen asleep: first touch wakes it and controls still work.
- [ ] **Step 2: Run** `pio test -e native` and `python3 -m unittest scripts/test_load_env.py` — expect all passing.
- [ ] **Step 3: Write `README.md`:** what it is, creating `.env`, build/flash/monitor commands, running the host tests, the two Mac tools.
