# Receiver Remote on Waveshare ESP32-S3-Touch-AMOLED-1.75 — Design (Phase 1)

Date: 2026-11-27 (revised after probing the real system from the Mac)

## Intent

A small round touch remote that sits on the home Wi-Fi and controls the
owner's Marantz SR5015 receiver directly: which of its two zones are on,
and how loud. It replaces opening a phone app for the two things done
most often.

Phase 2 (not designed here) adds Spotify playlist selection through the
Spotify Web API; the owner has Spotify Premium. Planned account link, to
be proven on the Mac first: a one-time browser login run from a Mac
script yields a long-lived refresh token, stored in `.env` with the
Spotify app's client id and secret and baked into the firmware like the
Wi-Fi settings; the device trades it for short-lived access tokens itself. Phase 1 must not make that
harder, but builds none of it.

## What the real system is

Probed on 2026-11-27 with `tools/heos_probe.py`:

- One device: Marantz SR5015 at 192.168.0.58 (wired). HEOS reports a
  single player (pid -1966420925, firmware 3.139.175) and no groups.
- Two zones, Main and Zone 2, each with its own power, volume, mute and
  source. At probe time: Main off, Zone 2 on, both volume 42, source NET.
- Zone state is not visible through HEOS. It is read and set through the
  receiver's own control port (TCP 23), which answered `PWON`, `ZMOFF`,
  `MV42`, `MVMAX 98`, `Z2ON`, `Z2NET`, `Z242`, `Z2MUOFF`.

## Goals

- Join Wi-Fi with no setup on the device, find the receiver without the
  user typing an IP address.
- Show both zones, each with an on/off toggle and its volume.
- Volume per zone. A zone that is off is never sent a volume command
  (owner's rule).
- Play/pause.
- A Spotify button on the main screen that opens the Spotify page
  (the page itself is designed separately, see Phase 2).
- Stay in sync when something else (app, front panel, IR remote) changes state.

## Non-goals (phase 1)

- Anything Spotify: browsing, playlists, login.
- Now-playing artwork, track title display.
- Source/input selection, surround modes, any other receiver setting.
- Multi-speaker HEOS grouping (there is only one HEOS device).
- Battery operation and power tuning, IMU, RTC, audio codec, microphones, SD card.
- Over-the-air updates.

## Anti-goals

- No bridge, server, phone app or cloud service. The device talks to the
  receiver on the LAN and nothing else.
- No hard-coded receiver IP in firmware.
- The UI must never show state it has not confirmed from the receiver
  (no optimistic toggle that silently lies after a failed command).
- Never a sudden loud jump: no volume command above the cap (below).

## Constraints

Hardware (from Waveshare's repo `waveshareteam/ESP32-S3-Touch-AMOLED-1.75`,
`HARDWARE_REFERENCE.md`):

- ESP32-S3R8, 16 MB flash, 8 MB PSRAM. Native USB (GPIO19/20).
- Display: 466x466 round AMOLED, CO5300, QSPI. CS 12, SCLK 38, D0-D3 4/5/6/7,
  RST 39, TE 13. Brightness is a panel command, there is no backlight pin.
- Touch: CST9217, I2C 0x5A, SDA 15, SCL 14, INT 11, RST 40.
  (The wiki's "FT3168" mention is stale; the repo and examples use CST9217.)
- Shared I2C bus (SDA 15 / SCL 14) also carries AXP2101 PMIC 0x34 and
  TCA9554 expander 0x20. BOOT button GPIO0; PWR button via expander EXIO4.
- No rotary encoder, no hardware volume keys: all input is touch.

Software:

- Waveshare validates arduino-esp32 3.3.10 (wiki says 3.1.0), LVGL 8.4.0,
  SensorLib 0.3.1, XPowersLib 0.2.6, and a *bundled* GFX library rather than
  the Library Manager one. PlatformIO's stock espressif32 platform ships an
  older Arduino core, so the community `pioarduino` platform is required.

Two protocols, both plain TCP on the receiver, both needed:

- **Receiver control, port 23.** ASCII commands ended by `\r`; the
  receiver also pushes a line whenever state changes. Used for zone power,
  zone volume, mute.
- **HEOS CLI, port 1255.** One line per command, JSON replies and events.
  Used for play/pause/next now and for Spotify-related state in phase 2.
- The receiver is found by SSDP (`urn:schemas-denon-com:device:ACT-Denon:1`).

To verify on the Mac before firmware: how many simultaneous port-23
connections the receiver accepts (older models allow one, which would
stop the Mac tool and the remote being connected together); whether it
answers on port 23 from network standby; half-step volume lines such as
`MV425` (= 42.5).

## Approaches

1. **PlatformIO + Arduino (pioarduino) + LVGL — chosen by the owner.**
   PlatformIO is already installed, networking code is short, Waveshare
   ships Arduino examples for the board. Risk: driver/core version fit.
2. **ESP-IDF + Waveshare board package + LVGL.** Best-supported vendor
   path; costs a new toolchain and more boilerplate. This is the fallback
   if board bring-up (below) fails.
3. **ESPHome / Home Assistant.** Dropped: needs Home Assistant, limits UI.

## Design

### Build order

0. **Protocols on the Mac first (owner's decision).** `tools/heos_probe.py`
   (Python, standard library only) discovers the receiver and exercises
   every command and event below against the real system. It settles the
   exact reply formats and the open points listed under Constraints, and
   its recorded replies become the fixtures for the firmware's host tests.
   No ESP code is written until the protocols are understood here.
1. **Board bring-up (gate).** A PlatformIO project that shows an LVGL
   screen and responds to touch on the real board. If this cannot be made
   to work on Arduino, stop and switch to approach 2 before writing app code.
2. Protocol code, developed and unit-tested on the host
   (`pio test -e native`) against the recorded replies, then run on the
   board against the receiver.
3. UI wired to the protocol clients.

### Modules

Each has one job and a small interface; only `ui` knows LVGL, only
`board` knows pins.

- `board` — display, touch, PMIC init; LVGL display/input drivers; brightness.
- `net` — Wi-Fi connect/reconnect using the built-in credentials.
- `discovery` — SSDP M-SEARCH, returns the receiver's IP.
- `avr_protocol` — pure functions: build port-23 command strings, parse
  status lines into zone updates. No sockets, no Arduino types.
- `heos_protocol` — pure functions: build HEOS commands, parse reply and
  event JSON. No sockets, no Arduino types.
- `avr_client`, `heos_client` — each owns one TCP connection: send,
  receive, reconnect.
- `model` — current truth: per zone power/volume/mute, volume maximum,
  play state. Updated only from what the receiver says. Notifies the UI.
- `ui` — LVGL screens; turns touches into client requests, renders `model`.

Networking runs in its own FreeRTOS task; LVGL runs in another. They
exchange messages through queues, never share LVGL objects across tasks.

### Commands used

Port 23 (Main / Zone 2):

- Query: `ZM?` / `Z2?`, `MV?`, `Z2MU?`, `MU?`
- Power: `ZMON` `ZMOFF` / `Z2ON` `Z2OFF`
- Volume: `MVnn` / `Z2nn` (00-98; three digits = half step)
- Status lines pushed by the receiver use the same words (`ZMON`, `MV42`,
  `MVMAX 98`, `Z2ON`, `Z242`, `Z2MUOFF`, ...). Lines `Z2` followed by
  letters (`Z2NET`) are source names, not volumes.

Port 1255:

- `system/register_for_change_events?enable=on`
- `player/get_players`
- `player/get_play_state`, `player/set_play_state?pid=&state=play|pause`
- Event: `player_state_changed`

### Behaviour

Layout chosen by the owner from mockups ("B — two halves, two arcs";
mockups kept in `.superpowers/brainstorm/`).

```
        ╭─────────────╮
      ╱ ▌             ▐ ╲
     │ ▌  MAIN │ ZONE 2  ▐ │
     │ ▌   35  ⏯   OFF   ▐ │
      ╲ ▌     (S)      ▐ ╱
        ╰─────────────╯
```

- The screen is split down the middle: left half Main zone, right half
  Zone 2. Each half shows the zone name and its volume as a large number.
- Each half has its own arc along its side of the screen edge. Dragging
  along an arc sets that zone's volume; the arc fills from the bottom up.
  There is no shared "both zones" volume control.
- Tapping the middle of a half turns that zone on or off. The arc strip
  at the edge only drags, so reaching for the volume cannot toggle power.
  Turning a zone on while the receiver is in standby powers it up.
  Turning Main on from the remote also selects the HEOS source for it
  (`SINET`), once the receiver reports Main on (owner's request).
- A zone that is off shows "OFF" instead of its number, its arc is dim
  and does not respond, and **no volume command is ever sent for it**
  (owner's rule).
- Volume is capped at a build-time maximum, default 60, and never above
  the receiver's own `MVMAX` (builder's call). The arc's full length is
  the cap. While dragging, commands are rate-limited (about 5 per second)
  and the final value is always sent on release.
- Centre: play/pause, through HEOS. Above it: next track (owner's request
  after trying the device), a 36 px-radius button at (233,126).
- Bottom centre: a Spotify button that opens the Spotify page (owner's
  request). Until that page is built it shows a "coming soon" page with a
  back gesture.
- Top centre: battery icon and percentage in numbers (owner's request),
  read from the AXP2101 every 10 s; hidden when no battery is connected.
- Under play/pause: the current song ("song - artist"), from HEOS, scrolling
  sideways when it does not fit (owner's request).
- Spotify page (owner's request, built after the Mac tool proved the API):
  all the account's playlists in a scrolling list, the ones played from this
  remote first, most recent at the top, then the rest in Spotify's order.
  Tapping one asks "Play this playlist?" with Cancel and Play (owner's
  request); Play starts it on the receiver and returns to the main screen,
  Cancel returns to the list with nothing changed. The
  account link is a refresh token in `.env`, obtained once on the Mac with
  `tools/spotify_probe.py login`.
- Zone names are "Main" and "Zone 2", changeable at build time.
- Look: black background, one colour per zone (amber `#ffb020` for Main,
  teal `#2fd3c8` for Zone 2), white numerals, Spotify green `#1DB954`
  for the Spotify button (builder's pick from the mockups; the owner had
  not chosen between the three looks when approving the build).

**Wi-Fi setup (owner's decision).** The network name and password live in
a git-ignored `.env` file in the project root (`WIFI_SSID`,
`WIFI_PASSWORD`); a PlatformIO pre-build script bakes them into the
firmware. The device connects by itself on boot. There is no hotspot,
portal or phone pairing; changing network means editing `.env` and
reflashing. A committed `.env.example` documents the keys. The build
fails with a clear message if `.env` is missing. The volume cap and zone
names are read from the same file.

**Screen and power.** On USB power: dims after 30 s without touch, screen
off after 2 min, everything stays connected, first touch wakes without
acting. On battery (owner's request after seeing it drain): Wi-Fi power
saving on, dims after 20 s, and after 60 s the remote goes into deep sleep
(screen and Wi-Fi off). A touch or the BOOT button wakes it; it restarts and
is usable again in a few seconds, and the waking touch does nothing else.

### Errors

- No Wi-Fi: full-screen "Connecting to <ssid>…", automatic retry.
- Receiver not found: "Receiver not found", rescan every 10 s.
- Either connection drops: reconnect, then rediscover; the UI shows a
  small "reconnecting" state. Zone controls need port 23, transport
  controls need HEOS; each set is disabled only while its own connection
  is down.
- No confirmation of a command within 3 s: the control snaps back to the
  model's value.

### Testing

- `avr_protocol`, `heos_protocol`, `model`: host unit tests from recorded
  receiver output — including the off-zone rule, the cap, half-step
  volumes, and source lines that look like volumes.
- On-device: manual checklist against the receiver (discover, toggle each
  zone, each zone's volume, change from the front panel and see
  it reflected, pull the receiver's network and watch recovery).

## Left to the builder

- Exact library versions and whether to vendor Waveshare's bundled GFX
  library or use upstream Arduino_GFX, decided during bring-up.
- LVGL memory/buffer configuration, fonts, colours, animation.
- File layout inside `src/` and `lib/`.

## Builder's calls (not decided by the owner)

- Volume cap, default 60.
- Play/pause kept in the centre; next track dropped.
- Tap the middle of a half to toggle; the edge strip only drags.
- Spotify button at bottom centre; arcs shortened slightly to clear it.
- Colour-per-zone look.
- No Wi-Fi fallback at all (follows from "no phone").
- Screen dim/sleep timings.
